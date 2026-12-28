/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/gfp.h>
#include <linux/kernel.h>
#include <linux/radix-tree.h>
#include <linux/rcupdate.h>
#include <linux/xarray.h>
#include "test.h"

/*
 * The model is a sorted table of the indices in use.  They come in groups
 * around places where the tree changes its height, and at both ends.
 */
#define NKEYS	400

static unsigned long key[NKEYS];
static char object[NKEYS];
static bool in[NKEYS];
static bool tag[NKEYS][3];
static uint64_t rnd = 3;

static int
cmp_key(const void *a, const void *b)
{
	return cmp_int(*(const unsigned long *)a, *(const unsigned long *)b);
}

static unsigned long
random_key(void)
{
	unsigned int shift = test_rand(&rnd) % BITS_PER_LONG;
	unsigned long near = test_rand(&rnd) % 6 - 3;

	switch (test_rand(&rnd) % 4) {
	case 0:
		return test_rand(&rnd) % 200;
	case 1:
		return ULONG_MAX - test_rand(&rnd) % 100;
	case 2:
		return (1UL << shift) + near;
	default:
		return (unsigned long)test_rand(&rnd) >> shift;
	}
}

static void
make_keys(void)
{
	unsigned int i, n;

	for (i = 0; i < NKEYS; i++)
		key[i] = random_key();
	do {
		qsort(key, NKEYS, sizeof(key[0]), cmp_key);
		for (i = 1, n = 0; i < NKEYS; i++)
			if (key[i] == key[i - 1]) {
				key[i - 1] = random_key();
				n++;
			}
	} while (n > 0);
	memset(in, 0, sizeof(in));
	memset(tag, 0, sizeof(tag));
}

/* The first from i on that is in, with tag t if that is less than 3. */
static unsigned int
model_next(unsigned int i, unsigned int t)
{
	while (i < NKEYS && !(in[i] && (t == XTREE_ANY || tag[i][t])))
		i++;
	return i;
}

static void
check_gang(struct radix_tree_root *r, unsigned int t)
{
	void *got[40];
	unsigned long first;
	unsigned int from, i, k, n, max;

	from = test_rand(&rnd) % NKEYS;
	first = key[from] - test_rand(&rnd) % 2;
	while (from > 0 && key[from - 1] >= first)
		from--;
	if (first > key[from])		/* it wrapped */
		return;
	max = test_rand(&rnd) % 40 + 1;
	n = t == XTREE_ANY ? radix_tree_gang_lookup(r, got, first, max) :
	    radix_tree_gang_lookup_tag(r, got, first, max, t);
	for (k = 0, i = model_next(from, t); k < n; k++) {
		CHECK(i < NKEYS && got[k] == &object[i]);
		i = model_next(i + 1, t);
	}
	CHECK(n == max || i == NKEYS);
}

static void
radix_step(struct radix_tree_root *r, bool preload)
{
	unsigned int k = test_rand(&rnd) % NKEYS, t = test_rand(&rnd) % 3;
	void *want = in[k] ? &object[k] : NULL;
	int error;

	switch (test_rand(&rnd) % 6) {
	case 0:
	case 1:
		if (preload)
			CHECK(radix_tree_preload(GFP_KERNEL) == 0);
		error = radix_tree_insert(r, key[k], &object[k]);
		if (preload)
			radix_tree_preload_end();
		CHECK(error == (in[k] ? -EEXIST : 0));
		in[k] = true;
		break;
	case 2:
		CHECK(radix_tree_delete(r, key[k]) == want);
		in[k] = false;
		memset(tag[k], 0, sizeof(tag[k]));
		break;
	case 3:
		CHECK(radix_tree_tag_set(r, key[k], t) == want);
		tag[k][t] = in[k];
		break;
	case 4:
		CHECK(radix_tree_tag_clear(r, key[k], t) == want);
		tag[k][t] = false;
		break;
	default:
		CHECK(radix_tree_lookup(r, key[k]) == want);
		CHECK(radix_tree_lookup(r, key[k] + 1) == (k + 1 < NKEYS &&
		    key[k + 1] == key[k] + 1 && in[k + 1] ?
		    &object[k + 1] : key[k] == ULONG_MAX && key[0] == 0 &&
		    in[0] ? &object[0] : NULL));
	}
	CHECK(radix_tree_tagged(r, t) == (model_next(0, t) < NKEYS));
	CHECK(xport_xtree_get_mark(&r->tree, key[k], t) == tag[k][t]);
}

static void
radix_empty(struct radix_tree_root *r)
{
	unsigned int i;

	for (i = 0; i < NKEYS; i++)
		CHECK(radix_tree_delete(r, key[i]) ==
		    (in[i] ? &object[i] : NULL));
	CHECK(xtree_empty(&r->tree) && r->tree.marks == 0);
}

static void
test_radix(gfp_t gfp)
{
	struct radix_tree_root r;
	int i, round;

	for (round = 0; round < 40; round++) {
		make_keys();
		INIT_RADIX_TREE(&r, gfp);
		for (i = 0; i < 4000; i++) {
			radix_step(&r, gfp == GFP_ATOMIC);
			if (i % 8 == 0)
				check_gang(&r, test_rand(&rnd) % 4);
			if (i % 500 == 0)
				os_rcu_barrier();
		}
		radix_empty(&r);
	}
}

/* An insertion that must not sleep has all it needs after a preload. */
static void
test_preload(void)
{
	struct radix_tree_root r, r2;
	unsigned int i;
	long before;

	test_nosleep_fails = true;
	for (i = 0; i < BITS_PER_LONG; i++) {
		INIT_RADIX_TREE(&r, GFP_ATOMIC);
		CHECK(radix_tree_preload(GFP_KERNEL) == 0);
		CHECK(radix_tree_preload(GFP_KERNEL) == 0);
		CHECK(radix_tree_insert(&r, 0, &object[0]) == 0);
		CHECK(radix_tree_insert(&r, 1UL << i, &object[1]) == 0);
		radix_tree_preload_end();
		radix_tree_preload_end();
		CHECK(radix_tree_lookup(&r, 1UL << i) == &object[1]);
		CHECK(radix_tree_delete(&r, 1UL << i) == &object[1]);
		CHECK(radix_tree_delete(&r, 0) == &object[0]);
		os_rcu_barrier();
	}
	test_nosleep_fails = false;

	/* Two at a time each have enough for the largest insertion. */
	test_nosleep_fails = true;
	xport_radix_fini();
	INIT_RADIX_TREE(&r, GFP_ATOMIC);
	INIT_RADIX_TREE(&r2, GFP_ATOMIC);
	for (i = 0; i < 2; i++) {
		CHECK(radix_tree_preload(GFP_KERNEL) == 0);
		CHECK(radix_tree_preload(GFP_KERNEL) == 0);
		CHECK(radix_tree_insert(&r, i ? ULONG_MAX : 0, object) == 0);
		CHECK(radix_tree_insert(&r2, i ? ULONG_MAX : 0, object) == 0);
		radix_tree_preload_end();
		radix_tree_preload_end();
	}
	test_nosleep_fails = false;

	/* No node is freed before the readers have left. */
	os_rcu_barrier();
	before = test_allocated;
	CHECK(radix_tree_delete(&r, ULONG_MAX) == object);
	CHECK(radix_tree_delete(&r, 0) == object);
	CHECK(test_allocated == before && xtree_empty(&r.tree));
	os_rcu_barrier();
	CHECK(test_allocated < before);
	xport_xtree_destroy(&r2.tree);

	/* Without memory it says so and nothing is lost. */
	xport_radix_fini();
	INIT_RADIX_TREE(&r, GFP_NOFS);
	for (i = 1; i <= XTREE_MAXNEED; i++) {
		test_fail_in = (int)i;
		CHECK(radix_tree_preload(GFP_KERNEL) == -ENOMEM);
		xport_radix_fini();
		test_fail_in = i <= (BITS_PER_LONG + 5) / 6 ? (int)i : 0;
		if (test_fail_in == 0)
			continue;
		CHECK(radix_tree_insert(&r, ULONG_MAX, object) == -ENOMEM);
		CHECK(xtree_empty(&r.tree));
	}
	test_fail_in = 0;
}

void
test_trees(void)
{
	test_radix(GFP_NOFS);
	test_radix(GFP_ATOMIC);
	test_preload();
}

static DEFINE_XARRAY_ALLOC(ids);

static void
test_xa_alloc(void)
{
	u32 id[100], got = 77;
	unsigned long index;
	void *e;
	int i;

	CHECK(xa_empty(&ids));
	for (i = 0; i < 100; i++) {
		CHECK(xa_alloc(&ids, &id[i], &object[i], xa_limit_32b,
		    GFP_KERNEL) == 0);
		CHECK(id[i] == (u32)i);
	}
	CHECK(xa_erase(&ids, 40) == &object[40]);
	CHECK(xa_erase(&ids, 40) == NULL);
	CHECK(xa_erase(&ids, 50) == &object[50]);
	CHECK(xa_alloc(&ids, &got, object, xa_limit_32b, GFP_KERNEL) == 0);
	CHECK(got == 40);
	CHECK(xa_alloc(&ids, &got, object, ((struct xa_limit) { .max = 49 }),
	    GFP_KERNEL) == -EBUSY && got == 40);
	i = 0;
	xa_for_each(&ids, index, e) {
		CHECK(index == (unsigned long)i && e != NULL);
		i += i == 49 ? 2 : 1;
	}
	CHECK(i == 100);
	xa_destroy(&ids);
	CHECK(xa_empty(&ids));
	xa_for_each(&ids, index, e)
		CHECK(0);
	test_fail_in = 1;
	CHECK(xa_alloc(&ids, &got, object, xa_limit_32b, GFP_KERNEL) ==
	    -ENOMEM);
	CHECK(xa_empty(&ids) && got == 40);
}

static void
check_marked(struct xarray *xa, xa_mark_t mark)
{
	XA_STATE(xas, xa, 0);
	unsigned int i = model_next(0, mark);
	char *e;

	rcu_read_lock();
	xas_for_each_marked(&xas, e, ULONG_MAX, mark) {
		CHECK(e == &object[i] && xas.xa_index == key[i]);
		i = model_next(i + 1, mark);
	}
	rcu_read_unlock();
	CHECK(i == NKEYS);
}

static void
check_find(struct xarray *xa, unsigned int mark)
{
	unsigned int from = test_rand(&rnd) % NKEYS;
	unsigned int to = from + test_rand(&rnd) % (NKEYS - from);
	unsigned int i = model_next(from, mark);
	unsigned long index = key[from];
	void *e;

	e = xa_find(xa, &index, key[to], mark);
	if (i > to)
		CHECK(e == NULL && index == key[from]);
	else
		CHECK(e == &object[i] && index == key[i]);
}

static void
xa_step(struct xarray *xa)
{
	unsigned int k = test_rand(&rnd) % NKEYS, m = test_rand(&rnd) % 3;
	void *want = in[k] ? &object[k] : NULL;

	switch (test_rand(&rnd) % 6) {
	case 0:
	case 1:
		CHECK(xa_insert(xa, key[k], &object[k], GFP_KERNEL) ==
		    (in[k] ? -EBUSY : 0));
		in[k] = true;
		break;
	case 2:
		CHECK(xa_erase(xa, key[k]) == want);
		in[k] = false;
		memset(tag[k], 0, sizeof(tag[k]));
		break;
	case 3:
		xa_set_mark(xa, key[k], m);
		tag[k][m] = in[k];
		break;
	case 4:
		xa_clear_mark(xa, key[k], m);
		tag[k][m] = false;
		break;
	default:
		CHECK(xa_load(xa, key[k]) == want);
	}
	CHECK(xa_get_mark(xa, key[k], m) == tag[k][m]);
	CHECK(xa_marked(xa, m) == (model_next(0, m) < NKEYS));
}

/* As XFS takes a free zone. */
static void
test_xas_clear(struct xarray *xa)
{
	XA_STATE(xas, xa, 0);
	unsigned int i = model_next(0, XA_MARK_0);
	void *e;

	xas_lock(&xas);
	xas_for_each_marked(&xas, e, ULONG_MAX, XA_MARK_0)
		break;
	if (e != NULL) {
		xas_clear_mark(&xas, XA_MARK_0);
		CHECK(e == &object[i]);
		tag[i][XA_MARK_0] = false;
	} else
		CHECK(i == NKEYS);
	xas_unlock(&xas);
	check_marked(xa, XA_MARK_0);
}

void
test_xarray(void)
{
	struct xarray xa;
	int i, round;

	test_xa_alloc();
	for (round = 0; round < 20; round++) {
		make_keys();
		xa_init(&xa);
		for (i = 0; i < 4000; i++) {
			xa_step(&xa);
			if (i % 4 == 0)
				check_find(&xa, test_rand(&rnd) % 4);
			if (i % 50 == 0)
				check_marked(&xa, test_rand(&rnd) % 3);
			if (i % 50 == 25)
				test_xas_clear(&xa);
		}
		xa_destroy(&xa);
		CHECK(xa_empty(&xa) && xa_load(&xa, key[0]) == NULL);
		CHECK(!xa_marked(&xa, XA_MARK_1));
	}
}
