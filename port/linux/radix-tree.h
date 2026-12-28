/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RADIX_TREE_H_
#define _PORT_LINUX_RADIX_TREE_H_

#include <linux/types.h>
#include "xtree.h"

/*
 * The caller has a lock around every change.  Lookups may be made under
 * rcu_read_lock instead.
 */
struct radix_tree_root {
	struct xtree	tree;
	gfp_t		gfp;
};

#undef INIT_RADIX_TREE
#define INIT_RADIX_TREE(r, g)						\
	((void)(*(r) = (struct radix_tree_root) { .gfp = (g) }))

/*
 * If the gfp given to INIT_RADIX_TREE does not allow sleeping, an insertion
 * takes its memory from what radix_tree_preload has put aside.  So each has
 * to come between a radix_tree_preload that returned 0 and its
 * radix_tree_preload_end.  Unlike on Linux it is allowed to sleep there.
 */
#define radix_tree_preload	xport_radix_preload
#define radix_tree_preload_end	xport_radix_preload_end
#define radix_tree_insert	xport_radix_insert
int	xport_radix_preload(gfp_t gfp);
void	xport_radix_preload_end(void);
int	xport_radix_insert(struct radix_tree_root *r, unsigned long index,
	    void *item);			/* 0, -EEXIST or -ENOMEM */
void	xport_radix_fini(void);

static inline void *
radix_tree_delete(struct radix_tree_root *r, unsigned long index)
{
	return xport_xtree_delete(&r->tree, index);
}

static inline void *
radix_tree_lookup(const struct radix_tree_root *r, unsigned long index)
{
	return xport_xtree_load(&r->tree, index);
}

static inline unsigned int
radix_tree_gang_lookup(const struct radix_tree_root *r, void **results,
    unsigned long first, unsigned int max_items)
{
	return xport_xtree_gang(&r->tree, results, first, max_items,
	    XTREE_ANY);
}

static inline unsigned int
radix_tree_gang_lookup_tag(const struct radix_tree_root *r, void **results,
    unsigned long first, unsigned int max_items, unsigned int tag)
{
	return xport_xtree_gang(&r->tree, results, first, max_items, tag);
}

static inline void *
radix_tree_tag_set(struct radix_tree_root *r, unsigned long index,
    unsigned int tag)
{
	return xport_xtree_set_mark(&r->tree, index, tag);
}

static inline void *
radix_tree_tag_clear(struct radix_tree_root *r, unsigned long index,
    unsigned int tag)
{
	return xport_xtree_clear_mark(&r->tree, index, tag);
}

static inline bool
radix_tree_tagged(const struct radix_tree_root *r, unsigned int tag)
{
	return xtree_marked(&r->tree, tag);
}

#endif /* _PORT_LINUX_RADIX_TREE_H_ */
