/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_XTREE_H_
#define _PORT_XTREE_H_

#include <linux/types.h>

/*
 * The tree behind both radix_tree_root and xarray: pointers indexed by an
 * unsigned long, with a few marks on each.
 *
 * Changes need a lock, which is the caller's.  Lookups need either that lock
 * or os_rcu_enter; without the lock they see each change to an entry either
 * whole or not at all, but several changes in any order.
 */
#define XTREE_MARKS	3
#define XTREE_ANY	XTREE_MARKS	/* instead of a mark: every entry */

struct xtree_node;

struct xtree {
	struct xtree_node	*root;
	unsigned int		 marks;		/* bit n: some entry has mark n */
};

/* Nodes that wait to be used by an insertion. */
struct xtree_spare {
	struct xtree_node	*first;
	unsigned int		 count;
};

/* No insertion needs more than this. */
#define XTREE_MAXNEED							\
	(2 * ((__SIZEOF_LONG__ * 8 + 5) / 6) - 1)

struct xtree_node *xport_xtree_node_alloc(gfp_t gfp);
void	 xport_xtree_spare_put(struct xtree_spare *s, struct xtree_node *n);
struct xtree_node *xport_xtree_spare_get(struct xtree_spare *s);
void	 xport_xtree_spare_free(struct xtree_spare *s);

unsigned int xport_xtree_need(const struct xtree *t, unsigned long index);
int	 xport_xtree_insert(struct xtree *t, unsigned long index, void *item,
	    struct xtree_spare *s);
void	*xport_xtree_delete(struct xtree *t, unsigned long index);
void	 xport_xtree_destroy(struct xtree *t);

void	*xport_xtree_load(const struct xtree *t, unsigned long index);
void	*xport_xtree_find(const struct xtree *t, unsigned long *index,
	    unsigned long max, unsigned int mark);
unsigned int xport_xtree_gang(const struct xtree *t, void **results,
	    unsigned long index, unsigned int nresults, unsigned int mark);

void	*xport_xtree_set_mark(struct xtree *t, unsigned long index,
	    unsigned int mark);
void	*xport_xtree_clear_mark(struct xtree *t, unsigned long index,
	    unsigned int mark);
bool	 xport_xtree_get_mark(const struct xtree *t, unsigned long index,
	    unsigned int mark);

static inline bool
xtree_empty(const struct xtree *t)
{
	return __atomic_load_n(&t->root, __ATOMIC_RELAXED) == NULL;
}

/* mark is not XTREE_ANY here. */
static inline bool
xtree_marked(const struct xtree *t, unsigned int mark)
{
	return (__atomic_load_n(&t->marks, __ATOMIC_RELAXED) >> mark) & 1;
}

#endif /* _PORT_XTREE_H_ */
