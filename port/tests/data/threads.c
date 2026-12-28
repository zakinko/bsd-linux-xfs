/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Readers without a lock against writers.  Some entries stay all the time,
 * and must be found at every moment; the others come and go, and are freed
 * after the readers have left, so that a reader that gets hold of one too
 * late is caught by the address sanitizer or by the mark in it.
 */

#include <linux/gfp.h>
#include <linux/kernel.h>
#include <linux/llist.h>
#include <linux/radix-tree.h>
#include <linux/rcupdate.h>
#include <linux/rhashtable.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include "test.h"

#define NREADERS	3
#define NWRITERS	2
#define ALIVE		0x600dU

struct obj {
	struct rhash_head	head;
	int64_t			key;
	unsigned int		alive;
	struct os_rcu		rcu;
	struct llist_node	stack;
};

static bool stop;

static void
free_obj(struct os_rcu *r)
{
	kfree(container_of(r, struct obj, rcu));
}

static struct obj *
new_obj(int64_t key)
{
	struct obj *o = kzalloc(sizeof(*o), GFP_KERNEL);

	o->key = key;
	o->alive = ALIVE;
	return o;
}

static void
check_obj(const struct obj *o, int64_t key)
{
	CHECK(o->alive == ALIVE && o->key == key);
}

static void
run_threads(void *(*reader)(void *), void *(*writer)(void *))
{
	pthread_t r[NREADERS], w[NWRITERS];
	uintptr_t i;

	__atomic_store_n(&stop, false, __ATOMIC_SEQ_CST);
	for (i = 0; i < NREADERS; i++)
		CHECK(pthread_create(&r[i], NULL, reader, (void *)i) == 0);
	for (i = 0; i < NWRITERS; i++)
		CHECK(pthread_create(&w[i], NULL, writer, (void *)i) == 0);
	for (i = 0; i < NWRITERS; i++)
		pthread_join(w[i], NULL);
	__atomic_store_n(&stop, true, __ATOMIC_SEQ_CST);
	for (i = 0; i < NREADERS; i++)
		pthread_join(r[i], NULL);
	os_rcu_barrier();
}

static bool
stopped(void)
{
	return __atomic_load_n(&stop, __ATOMIC_RELAXED);
}

/*
 * The tree.  Keys that divide by 1000 stay and have tag 0.  Those of the
 * writers reach far enough to make the tree grow and shrink.
 */
static struct radix_tree_root tree;
static DEFINE_SPINLOCK(tree_lock);
#define NSTAY	50

static void *
tree_writer(void *arg)
{
	uint64_t rnd = 10 + (uintptr_t)arg;
	unsigned long key;
	struct obj *o, *old;
	int i;

	for (i = 0; i < test_rounds; i++) {
		key = (unsigned long)(test_rand(&rnd) >> (33 +
		    test_rand(&rnd) % 25));
		if (key % 1000 == 0)
			key++;
		o = new_obj((int64_t)key);
		CHECK(radix_tree_preload(GFP_KERNEL) == 0);
		spin_lock(&tree_lock);
		old = radix_tree_delete(&tree, key);
		if (old == NULL)
			CHECK(radix_tree_insert(&tree, key, o) == 0);
		if (old == NULL && i % 2 == 0)
			CHECK(radix_tree_tag_set(&tree, key, 0) == o);
		spin_unlock(&tree_lock);
		radix_tree_preload_end();
		if (old != NULL) {
			kfree(o);
			os_rcu_call(&old->rcu, free_obj);
		}
		if (i % 64 == 0)
			os_rcu_barrier();
	}
	return NULL;
}

static void *
tree_reader(void *arg)
{
	struct obj *got[32];
	unsigned long next, stay;
	unsigned int i, n;
	bool tagged = (uintptr_t)arg % 2 == 0;

	while (!stopped()) {
		for (i = 0; i < NSTAY; i++) {
			os_rcu_enter();
			got[0] = radix_tree_lookup(&tree, i * 1000);
			CHECK(got[0] != NULL);
			check_obj(got[0], i * 1000);
			os_rcu_exit();
		}
		next = stay = 0;
		do {
			os_rcu_enter();
			n = tagged ? radix_tree_gang_lookup_tag(&tree,
			    (void **)got, next, 32, 0) :
			    radix_tree_gang_lookup(&tree, (void **)got, next,
			    32);
			for (i = 0; i < n; i++) {
				check_obj(got[i], got[i]->key);
				CHECK((unsigned long)got[i]->key >= next);
				next = (unsigned long)got[i]->key + 1;
				if (got[i]->key % 1000 == 0) {
					CHECK((unsigned long)got[i]->key ==
					    stay * 1000);
					stay++;
				}
			}
			os_rcu_exit();
		} while (n > 0);
		CHECK(stay == NSTAY);
		sched_yield();
	}
	return NULL;
}

static void
test_tree_threads(void)
{
	struct obj *o;
	unsigned long i;

	INIT_RADIX_TREE(&tree, GFP_ATOMIC);
	for (i = 0; i < NSTAY; i++) {
		CHECK(radix_tree_preload(GFP_KERNEL) == 0);
		CHECK(radix_tree_insert(&tree, i * 1000,
		    new_obj((int64_t)i * 1000)) == 0);
		radix_tree_preload_end();
		(void)radix_tree_tag_set(&tree, i * 1000, 0);
	}
	run_threads(tree_reader, tree_writer);
	while (radix_tree_gang_lookup(&tree, (void **)&o, 0, 1) == 1) {
		CHECK(radix_tree_delete(&tree, (unsigned long)o->key) == o);
		kfree(o);
	}
}

/*
 * The hash table.  The writers only add at first, so that it grows all the
 * time while the readers look for what was there from the start.
 */
static struct rhashtable table;

static int
obj_cmp(struct rhashtable_compare_arg *arg, const void *obj)
{
	return ((const struct obj *)obj)->key != *(const int64_t *)arg->key;
}

static const struct rhashtable_params obj_params = {
	.key_len	= sizeof(int64_t),
	.key_offset	= offsetof(struct obj, key),
	.head_offset	= offsetof(struct obj, head),
	.obj_cmpfn	= obj_cmp,
};

static struct obj *
table_find(int64_t key)
{
	return rhashtable_lookup(&table, &key, obj_params);
}

static void *
table_writer(void *arg)
{
	uint64_t rnd = 20 + (uintptr_t)arg;
	struct obj *o, *old;
	int64_t key;
	int i;

	for (i = 0; i < test_rounds; i++) {
		/* Each has its own to take out, all fight over the rest. */
		key = 1000 + i * NWRITERS + (int64_t)(uintptr_t)arg;
		o = new_obj(key);
		CHECK(rhashtable_lookup_get_insert_fast(&table, &o->head,
		    obj_params) == NULL);
		if (i % 4 != 0) {
			CHECK(rhashtable_remove_fast(&table, &o->head,
			    obj_params) == 0);
			os_rcu_call(&o->rcu, free_obj);
		}
		o = new_obj(1000000 + (int64_t)(test_rand(&rnd) % 500));
		os_rcu_enter();
		old = rhashtable_lookup_get_insert_fast(&table, &o->head,
		    obj_params);
		if (old != NULL)
			check_obj(old, o->key);
		os_rcu_exit();
		if (old != NULL)
			kfree(o);
		if (i % 64 == 0)
			os_rcu_barrier();
	}
	return NULL;
}

static void *
table_reader(void *arg)
{
	struct obj *o;
	int64_t key;

	while (!stopped()) {
		for (key = 0; key < 1500; key++) {
			os_rcu_enter();
			o = table_find(key);
			CHECK(o != NULL || key >= 1000);
			if (o != NULL)
				check_obj(o, key);
			os_rcu_exit();
		}
		sched_yield();
	}
	return NULL;
}

static void
table_drop(int64_t key)
{
	struct obj *o = table_find(key);

	if (o == NULL)
		return;
	CHECK(rhashtable_remove_fast(&table, &o->head, obj_params) == 0);
	kfree(o);
}

static void
test_table_threads(void)
{
	int64_t i;

	CHECK(rhashtable_init(&table, &obj_params) == 0);
	for (i = 0; i < 1000; i++)
		CHECK(rhashtable_lookup_get_insert_fast(&table,
		    &new_obj(i)->head, obj_params) == NULL);
	run_threads(table_reader, table_writer);
	CHECK(table.nbuckets > test_rounds / 4);
	for (i = 0; i < 1000 + test_rounds * NWRITERS; i++)
		table_drop(i);
	for (i = 0; i < 500; i++)
		table_drop(1000000 + i);
	CHECK(table.nelems == 0);
	rhashtable_destroy(&table);
}

/*
 * The stack: everything pushed comes out once, and somebody is told to look
 * whenever there is something.
 */
static struct llist_head stack;
static long taken, wakeups;

static void *
stack_writer(void *arg)
{
	int i;

	for (i = 0; i < test_rounds; i++)
		if (llist_add(&new_obj(i)->stack, &stack))
			__atomic_fetch_add(&wakeups, 1, __ATOMIC_SEQ_CST);
	return NULL;
}

static void *
stack_reader(void *arg)
{
	struct obj *o, *next;
	bool last;

	do {
		last = stopped();
		llist_for_each_entry_safe(o, next, llist_del_all(&stack),
		    stack) {
			CHECK(o->alive == ALIVE);
			kfree(o);
			__atomic_fetch_add(&taken, 1, __ATOMIC_RELAXED);
		}
	} while (!last);
	return NULL;
}

void
test_threads(void)
{
	test_tree_threads();
	test_table_threads();
	init_llist_head(&stack);
	taken = wakeups = 0;
	run_threads(stack_reader, stack_writer);
	CHECK(taken == test_rounds * NWRITERS && wakeups > 0);
}
