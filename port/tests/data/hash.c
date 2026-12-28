/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/kernel.h>
#include <linux/rcupdate.h>
#include <linux/rhashtable.h>
#include "test.h"

/* Laid out and compared like the buffers of XFS. */
struct map {
	int64_t			bn;
	int			len;
};

struct buf {
	struct rhash_head	head;
	int64_t			bn;
	int			len;
	bool			in;
};

static void (*during_walk)(struct rhashtable *ht);

static int
buf_cmp(struct rhashtable_compare_arg *arg, const void *obj)
{
	void (*hook)(struct rhashtable *) = during_walk;
	const struct map *m = arg->key;
	const struct buf *b = obj;

	BUILD_BUG_ON(offsetof(struct map, bn) != 0);
	if (hook != NULL) {
		during_walk = NULL;
		hook(arg->ht);
	}
	return b->bn != m->bn || b->len != m->len;
}

static const struct rhashtable_params params = {
	.min_size		= 32,
	.nelem_hint		= 16,
	.key_len		= sizeof(int64_t),
	.key_offset		= offsetof(struct buf, bn),
	.head_offset		= offsetof(struct buf, head),
	.automatic_shrinking	= true,
	.obj_cmpfn		= buf_cmp,
};

#define NBUFS	20000

static struct buf bufs[NBUFS];
static uint64_t rnd = 4;

/* Two lengths for each block, which may both be there. */
static struct buf *
find(struct rhashtable *ht, int k)
{
	struct map m = { .bn = (k / 2) * 8, .len = k % 2 + 1 };
	struct buf *b;

	rcu_read_lock();
	b = rhashtable_lookup(ht, &m, params);
	rcu_read_unlock();
	return b;
}

static void
step(struct rhashtable *ht, int k)
{
	struct buf other = { .bn = bufs[k].bn, .len = bufs[k].len };
	struct buf *b = &bufs[k];

	CHECK(find(ht, k) == (b->in ? b : NULL));
	if (b->in) {
		CHECK(rhashtable_lookup_get_insert_fast(ht, &other.head,
		    params) == b);
		CHECK(rhashtable_remove_fast(ht, &other.head, params) ==
		    -ENOENT);
		CHECK(rhashtable_remove_fast(ht, &b->head, params) == 0);
	} else
		CHECK(rhashtable_lookup_get_insert_fast(ht, &b->head,
		    params) == NULL);
	b->in = !b->in;
}

static unsigned int
longest_chain(struct rhashtable *ht)
{
	struct rhash_head *e;
	unsigned int b, n, most = 0;

	for (b = 0; b < XPORT_RHT_MIN; b++) {
		n = 0;
		for (e = ht->seg[0][b]; e != NULL; e = e->next)
			n++;
		most = max(most, n);
	}
	return most;
}

static int nin;

static void
double_it(struct rhashtable *ht)
{
	int upto = nin * 2;

	while (nin < upto)
		step(ht, nin++);
}

/*
 * Every bucket is split while a reader is at the first entry of a chain, so
 * that it often goes on in the wrong one.  It must not miss what it is after.
 */
static void
test_split_during_walk(void)
{
	struct rhashtable ht;
	int k, round;

	for (round = 0; round < 50; round++) {
		CHECK(rhashtable_init(&ht, &params) == 0);
		for (nin = 0; nin < 150; nin++)
			step(&ht, nin);
		while (nin <= NBUFS / 2) {
			k = (int)(test_rand(&rnd) % 150);
			during_walk = double_it;
			CHECK(find(&ht, k) == &bufs[k]);
		}
		for (k = 0; k < nin; k++)
			bufs[k].in = false;
		rhashtable_destroy(&ht);
	}
}

void
test_rhashtable(void)
{
	struct rhashtable_params bad = params;
	struct rhashtable ht;
	int i;

	bad.obj_cmpfn = NULL;
	CHECK(rhashtable_init(&ht, &bad) == -EINVAL);
	for (i = 1; i <= 2; i++) {
		test_fail_in = i;
		CHECK(rhashtable_init(&ht, &params) == -ENOMEM);
		test_fail_in = 0;
	}
	CHECK(rhashtable_init(&ht, &params) == 0);
	for (i = 0; i < NBUFS; i++) {
		bufs[i].bn = (i / 2) * 8;
		bufs[i].len = i % 2 + 1;
		bufs[i].in = false;
	}

	/* It works without memory to grow, only slower. */
	test_nosleep_fails = true;
	for (i = 0; i < 500; i++)
		step(&ht, i);
	CHECK(ht.nbuckets == XPORT_RHT_MIN);
	test_nosleep_fails = false;
	for (; i < NBUFS; i++)
		step(&ht, i);
	CHECK(ht.nelems == NBUFS && ht.nbuckets >= NBUFS);
	CHECK(longest_chain(&ht) < 12);

	for (i = 0; i < 200000; i++)
		step(&ht, (int)(test_rand(&rnd) % NBUFS));
	for (i = 0; i < NBUFS; i++)
		if (bufs[i].in)
			step(&ht, i);
	CHECK(ht.nelems == 0);
	rhashtable_destroy(&ht);

	test_split_during_walk();
}
