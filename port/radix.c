/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The memory side of radix_tree_root; the tree is in xtree.c.
 *
 * Linux keeps the nodes put aside by radix_tree_preload for each CPU and
 * holds the thread on it until radix_tree_preload_end.  Not every system can
 * do that, so here they are in one pool with a count of the threads between
 * the two calls.  The pool holds enough for each of them, so whoever takes
 * what it needs leaves enough for the others.
 */

#include <linux/errno.h>
#include <linux/radix-tree.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

/* Kept for the next one, so that it need not allocate. */
#define POOL_KEEP	(2 * XTREE_MAXNEED)

static DEFINE_SPINLOCK(pool_lock);
static struct xtree_spare pool;
static unsigned int pool_users;

/* Join if there is enough for one more. */
static bool
pool_enter(void)
{
	bool ok;

	spin_lock(&pool_lock);
	ok = pool.count >= (pool_users + 1) * XTREE_MAXNEED;
	if (ok)
		pool_users++;
	spin_unlock(&pool_lock);
	return ok;
}

int
xport_radix_preload(gfp_t gfp)
{
	struct xtree_node *n;

	while (!pool_enter()) {
		n = xport_xtree_node_alloc(gfp);
		if (n == NULL)
			return -ENOMEM;
		spin_lock(&pool_lock);
		xport_xtree_spare_put(&pool, n);
		spin_unlock(&pool_lock);
	}
	return 0;
}

/* Move up to n nodes from one to the other. */
static void
spare_move(struct xtree_spare *to, struct xtree_spare *from, unsigned int n)
{
	while (n-- > 0 && from->count > 0)
		xport_xtree_spare_put(to, xport_xtree_spare_get(from));
}

void
xport_radix_preload_end(void)
{
	struct xtree_spare extra = { NULL, 0 };
	unsigned int keep;

	spin_lock(&pool_lock);
	pool_users--;
	keep = pool_users * XTREE_MAXNEED + POOL_KEEP;
	if (pool.count > keep)
		spare_move(&extra, &pool, pool.count - keep);
	spin_unlock(&pool_lock);
	xport_xtree_spare_free(&extra);
}

static void
get_nodes(struct xtree_spare *s, unsigned int need, gfp_t gfp)
{
	struct xtree_node *n;

	if ((gfp & __GFP_DIRECT_RECLAIM) == 0) {
		spin_lock(&pool_lock);
		spare_move(s, &pool, need);
		spin_unlock(&pool_lock);
		return;
	}
	while (s->count < need) {
		n = xport_xtree_node_alloc(gfp);
		if (n == NULL)
			return;
		xport_xtree_spare_put(s, n);
	}
}

int
xport_radix_insert(struct radix_tree_root *r, unsigned long index, void *item)
{
	struct xtree_spare s = { NULL, 0 };
	int error;

	get_nodes(&s, xport_xtree_need(&r->tree, index), r->gfp);
	error = xport_xtree_insert(&r->tree, index, item, &s);
	xport_xtree_spare_free(&s);
	return error;
}

void
xport_radix_fini(void)
{
	xport_xtree_spare_free(&pool);
}
