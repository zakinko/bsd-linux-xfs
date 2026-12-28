/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "sync_test.h"
#include <linux/delay.h>
#include <linux/list.h>
#include <linux/list_lru.h>
#include <linux/percpu.h>
#include <linux/percpu_counter.h>
#include <linux/rcupdate.h>
#include <linux/sched/mm.h>
#include <linux/shrinker.h>
#include <linux/printk.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>

#define PAGE_BYTES	((size_t)1 << OS_PAGE_SHIFT)

static bool
is_filled(const unsigned char *p, size_t n, unsigned char c)
{

	while (n-- > 0)
		if (*p++ != c)
			return false;
	return true;
}

static void
size_check(size_t size)
{
	unsigned char *p, *q;
	size_t align = size & -size;

	p = kzalloc(size, GFP_KERNEL);
	CHECK(p != NULL && is_filled(p, size, 0));
	CHECK((uintptr_t)p % (align < PAGE_BYTES ? align : PAGE_BYTES) == 0);
	CHECK((uintptr_t)p % 16 == 0);
	CHECK(!is_vmalloc_addr(p));
	memset(p, 0x11, size);
	q = krealloc(p, size + 100, GFP_NOFS | __GFP_ZERO);
	CHECK(q != NULL && is_filled(q, size, 0x11));
	CHECK(is_filled(q + size, 100, 0));
	p = krealloc(q, size / 2 + 1, GFP_KERNEL);
	CHECK(p != NULL && is_filled(p, size / 2 + 1, 0x11));
	kfree(p);
}

struct aligned_thing {
	char			first;
	int			x ____cacheline_aligned;
};

static void
construct(void *p)
{

	memset(p, 0x33, 100);
}

static void
cache_check(void)
{
	struct kmem_cache *c;
	void *p[20];
	unsigned int i, align;

	for (align = 0; align <= 256; align = align == 0 ? 64 : align * 2) {
		c = kmem_cache_create("test", 192, align, SLAB_HWCACHE_ALIGN,
		    construct);
		CHECK(c != NULL);
		for (i = 0; i < 20; i++) {
			p[i] = kmem_cache_alloc(c, GFP_KERNEL);
			CHECK(p[i] != NULL && is_filled(p[i], 100, 0x33));
			CHECK((uintptr_t)p[i] % (align < 64 ? 64 : align) == 0);
			memset(p[i], 0, 192);
		}
		for (i = 0; i < 20; i++)
			kmem_cache_free(c, p[i]);
		kmem_cache_destroy(c);
	}
}

static void
flags_check(void)
{
	unsigned int outer, inner;

	CHECK(xport_gfp_to_os(GFP_KERNEL) == 0);
	CHECK(xport_gfp_to_os(GFP_NOFS) == OS_M_NOFS);
	CHECK(xport_gfp_to_os(GFP_NOIO | __GFP_ZERO) ==
	    (OS_M_NOFS | OS_M_ZERO));
	CHECK(xport_gfp_to_os(GFP_ATOMIC) & OS_M_NOSLEEP);
	outer = memalloc_nofs_save();
	inner = memalloc_nofs_save();
	CHECK(xport_gfp_to_os(GFP_KERNEL) == OS_M_NOFS);
	CHECK(current->flags & PF_MEMALLOC_NOFS);
	memalloc_nofs_restore(inner);
	CHECK(xport_gfp_to_os(GFP_KERNEL) == OS_M_NOFS);
	memalloc_nofs_restore(outer);
	CHECK(xport_gfp_to_os(GFP_KERNEL) == 0);
}

static void
failure_check(void)
{
	struct aligned_thing *t;
	void *p;

	os_user_fail_allocs(1);
	CHECK(kmalloc(100, GFP_KERNEL) == NULL);
	os_user_fail_allocs(2);
	CHECK(kvmalloc(100000, GFP_KERNEL) == NULL);
	CHECK(vmalloc(5000) == NULL);
	os_user_fail_allocs(3);
	p = kmalloc(100, GFP_NOFS | __GFP_NOFAIL);
	CHECK(p != NULL);
	kfree(p);
	os_user_fail_allocs(0);
	CHECK(kmalloc_objs(*t, SIZE_MAX / 16, GFP_KERNEL | __GFP_NOFAIL) ==
	    NULL);
	CHECK(kvmalloc_array(SIZE_MAX / 2, 3, GFP_KERNEL) == NULL);

	p = kmalloc(0, GFP_KERNEL);
	CHECK(p != NULL);
	p = krealloc(p, 10, GFP_KERNEL);
	CHECK(p != NULL);
	kfree(krealloc(p, 0, GFP_KERNEL));
	kfree(NULL);

	t = kzalloc_obj(*t);
	CHECK((uintptr_t)&t->x % XPORT_CACHE_LINE == 0 && t->x == 0);
	kfree(t);
	t = kzalloc_objs(struct aligned_thing, 3, GFP_NOFS);
	CHECK((uintptr_t)t % XPORT_CACHE_LINE == 0);
	kfree(t);
}

static void
memory_thread(unsigned int n)
{
	void *p[32] = { NULL };
	unsigned int i, slot;
	size_t size;

	for (i = 0; i < 5000; i++) {
		slot = (i * 13 + n) % 32;
		size = 1 + (i * 7919U + n) % (i % 16 == 0 ? 70000 : 3000);
		kfree(p[slot]);
		p[slot] = i % 5 == 0 ? vmalloc(size) :
		    kmalloc(size, GFP_NOFS);
		CHECK(p[slot] != NULL);
		CHECK(is_vmalloc_addr(p[slot]) == (i % 5 == 0));
		memset(p[slot], (int)n, size);
	}
	for (i = 0; i < 32; i++)
		kvfree(p[i]);
}

/*
 * A reader never sees what was freed.
 */
struct shared {
	struct callback_head	rcu;
	unsigned long		a, b;
};
static struct shared *shared;
static struct kmem_cache *shared_cache;

static void
shared_free(struct callback_head *h)
{

	kmem_cache_free(shared_cache, h);
}

static void
rcu_thread(unsigned int n)
{
	struct shared *s, *old;
	unsigned int i;

	for (i = 0; i < 2000; i++) {
		if (n != 0) {
			rcu_read_lock();
			rcu_read_lock();
			s = rcu_dereference(shared);
			CHECK(s->a == s->b);
			rcu_read_unlock();
			CHECK(s->a == s->b);
			rcu_read_unlock();
			continue;
		}
		s = kmem_cache_zalloc(shared_cache, GFP_KERNEL);
		CHECK(s != NULL);
		s->a = s->b = i;
		old = shared;
		rcu_assign_pointer(shared, s);
		if (i % 50 == 0) {
			synchronize_rcu();
			shared_free(&old->rcu);
		} else
			call_rcu(&old->rcu, shared_free);
	}
}

static void
rcu_check(void)
{

	shared_cache = kmem_cache_create("shared", sizeof(struct shared), 0, 0,
	    NULL);
	CHECK(shared_cache != NULL);
	shared = kmem_cache_zalloc(shared_cache, GFP_KERNEL);
	run_threads(NTHREADS, rcu_thread);
	rcu_barrier();
	kmem_cache_free(shared_cache, shared);
	kmem_cache_destroy(shared_cache);
	kfree_rcu_mightsleep(kmalloc(10, GFP_KERNEL));
}

/* What only our own formatter knows has to work in kasprintf as well. */
static void
format_check(const char *want, const char *fmt, ...)
{
	struct va_format vaf;
	va_list ap;
	char *s;

	va_start(ap, fmt);
	vaf.fmt = fmt;
	vaf.va = &ap;
	s = kasprintf(GFP_KERNEL, "%pV!", &vaf);
	va_end(ap);
	CHECK(s != NULL && strncmp(s, want, strlen(want)) == 0);
	CHECK(strcmp(s + strlen(want), "!") == 0);
	kfree(s);
}

void
test_memory(void)
{
	size_t before, size;
	char *s;

	(void)current;		/* it stays */
	before = os_user_allocated();
	for (size = 1; size < 3 * PAGE_BYTES; size += size < 300 ? 1 : 211)
		size_check(size);
	for (size = 1; size <= 65536; size *= 2)
		size_check(size);
	cache_check();
	flags_check();
	failure_check();
	format_check("12.bitmap", "%u.%s", 12U, "bitmap");
	s = kstrdup("abc", GFP_KERNEL);
	CHECK(s != NULL && strcmp(s, "abc") == 0);
	kfree(s);
	run_threads(NTHREADS, memory_thread);
	rcu_check();
	CHECK(os_user_allocated() == before);
}

/*
 * As the CIL uses it: plain changes to one CPU's data between get_cpu and
 * put_cpu.
 */
struct share {
	unsigned long	n;
	unsigned long	twin;
};
static struct share *shares;
static struct cpumask share_mask;
static struct percpu_counter total;
#define TOTAL_START	50000

static void
percpu_thread(unsigned int n)
{
	struct share *s;
	unsigned int i, cpu;

	(void)n;
	for (i = 0; i < 20000; i++) {
		cpu = get_cpu();
		CHECK(cpu == raw_smp_processor_id());
		s = this_cpu_ptr(shares);
		CHECK(s == per_cpu_ptr(shares, cpu));
		CHECK(s->n == s->twin);
		s->n++;
		if (!cpumask_test_cpu(cpu, &share_mask))
			(void)cpumask_test_and_set_cpu(cpu, &share_mask);
		s->twin++;
		put_cpu();
	}
}

/*
 * As xfs_dec_freecounter: take some, and put it back if that was too much.
 * Exactly as much as there is can be taken.
 */
static atomic64_t taken;

static void
counter_thread(unsigned int n)
{
	int64_t want;
	unsigned int i;

	for (i = 0; i < 20000; i++) {
		want = 1 + (i + n) % 5;
		percpu_counter_add_batch(&total, -want, 64);
		if (__percpu_counter_compare(&total, 0, 64) >= 0)
			atomic64_add(want, &taken);
		else
			percpu_counter_add_batch(&total, want, 64);
	}
}

void
test_percpu(void)
{
	unsigned long sum = 0;
	unsigned int cpu;

	shares = alloc_percpu(struct share);
	CHECK(shares != NULL);
	/* XFS has a pointer to such things that does not say what they are. */
	CHECK((void *)per_cpu_ptr(shares, 1) == per_cpu_ptr((void *)shares, 1));
	memset(&share_mask, 0, sizeof(share_mask));
	run_threads(NTHREADS, percpu_thread);
	for_each_cpu(cpu, &share_mask)
		sum += per_cpu_ptr(shares, cpu)->n;
	CHECK(sum == NTHREADS * 20000);
	for_each_possible_cpu(cpu)
		cpumask_clear_cpu(cpu, &share_mask);
	for_each_cpu(cpu, &share_mask)
		CHECK(false);
	free_percpu(shares);

	CHECK(percpu_counter_init(&total, TOTAL_START, GFP_KERNEL) == 0);
	atomic64_set(&taken, 0);
	run_threads(NTHREADS, counter_thread);
	CHECK(percpu_counter_sum(&total) >= 0);
	CHECK(percpu_counter_sum(&total) + atomic64_read(&taken) ==
	    TOTAL_START);
	percpu_counter_set(&total, -5);
	percpu_counter_inc(&total);
	percpu_counter_add(&total, INT64_C(1) << 40);
	percpu_counter_dec(&total);
	CHECK(percpu_counter_sum(&total) == (INT64_C(1) << 40) - 5);
	CHECK(percpu_counter_compare(&total, 1) > 0);
	CHECK(percpu_counter_compare(&total, INT64_MAX) < 0);
	percpu_counter_set(&total, -5);
	CHECK(percpu_counter_sum_positive(&total) == 0);
	CHECK(percpu_counter_read_positive(&total) == 0);
	CHECK(percpu_counter_compare(&total, -5) == 0);
	percpu_counter_destroy(&total);
}

/*
 * A cache of buffers in small: the shrinker takes those that were not used
 * again.
 */
struct thing {
	struct list_head	lru;
	int			lives;
	bool			busy;
};
static struct list_lru lru;
static unsigned int scans;

static enum lru_status
thing_isolate(struct list_head *item, struct list_lru_one *one, void *arg)
{
	struct thing *t = list_entry(item, struct thing, lru);

	if (t->busy)
		return LRU_SKIP;
	if (t->lives > 0) {
		t->lives--;
		return LRU_ROTATE;
	}
	list_lru_isolate_move(one, item, arg);
	return LRU_REMOVED;
}

static unsigned long
things_count(struct shrinker *s, struct shrink_control *sc)
{

	CHECK(s->private_data == &lru && sc->gfp_mask == GFP_KERNEL);
	return list_lru_shrink_count(&lru, sc);
}

static unsigned long
things_scan(struct shrinker *s, struct shrink_control *sc)
{
	LIST_HEAD(dispose);
	struct thing *t;
	unsigned long n;

	(void)s;
	scans++;
	n = list_lru_shrink_walk(&lru, sc, thing_isolate, &dispose);
	while (!list_empty(&dispose)) {
		t = list_first_entry(&dispose, struct thing, lru);
		list_del_init(&t->lru);
		kfree(t);
	}
	return n;
}

static struct thing *
thing_add(int lives, bool busy)
{
	struct thing *t = kzalloc_obj(*t);

	CHECK(t != NULL);
	INIT_LIST_HEAD(&t->lru);
	t->lives = lives;
	t->busy = busy;
	CHECK(list_lru_add_obj(&lru, &t->lru));
	CHECK(!list_lru_add_obj(&lru, &t->lru));
	return t;
}

void
test_lists(void)
{
	struct shrinker *s;
	struct thing *busy;
	unsigned int i;

	CHECK(list_lru_init(&lru) == 0);
	busy = thing_add(0, true);
	for (i = 0; i < 99; i++)
		(void)thing_add((int)(i % 2), false);
	s = shrinker_alloc(SHRINKER_NUMA_AWARE, "things:%d", 1);
	CHECK(s != NULL);
	s->count_objects = things_count;
	s->scan_objects = things_scan;
	s->private_data = &lru;
	s->batch = 40;
	shrinker_register(s);

	/* Too few to be worth it, until they add up. */
	scans = 0;
	CHECK(os_user_reclaim(30) == 0 && scans == 0);
	CHECK(os_user_reclaim(30) > 0 && scans == 1);
	for (i = 0; i < 10; i++)
		(void)os_user_reclaim(100);
	CHECK(list_lru_count(&lru) == 1);
	shrinker_free(s);
	CHECK(os_user_reclaim(100) == 0);

	CHECK(list_lru_del_obj(&lru, &busy->lru));
	CHECK(!list_lru_del_obj(&lru, &busy->lru));
	kfree(busy);
	list_lru_destroy(&lru);
}
