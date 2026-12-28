/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_XARRAY_H_
#define _PORT_LINUX_XARRAY_H_

#include <linux/err.h>
#include <linux/limits.h>
#include <linux/spinlock.h>
#include <linux/types.h>
#include "xtree.h"

/*
 * Like a radix tree, with the lock inside.  Functions called xa_ do their
 * own locking, or need none; those called xas_ leave it to the caller.
 */
typedef unsigned int xa_mark_t;

#define XA_MARK_0	0U
#define XA_MARK_1	1U
#define XA_MARK_2	2U
#define XA_PRESENT	XTREE_ANY

struct xarray {
	struct xtree	tree;
	spinlock_t	xa_lock;
};

/*
 * A lock that is all zero is one that DEFINE_SPINLOCK made.  xa_alloc works
 * on any xarray here.
 */
#undef DEFINE_XARRAY_ALLOC
#define DEFINE_XARRAY_ALLOC(name)					\
	struct xarray name = { .tree = { .root = NULL } }

struct xa_limit {
	u32	max;
	u32	min;
};
#define xa_limit_32b	((struct xa_limit) { .min = 0, .max = UINT_MAX })

#define xa_lock(xa)	spin_lock(&(xa)->xa_lock)
#define xa_unlock(xa)	spin_unlock(&(xa)->xa_lock)

static inline void
xa_init(struct xarray *xa)
{
	xa->tree = (struct xtree) { .root = NULL };
	spin_lock_init(&xa->xa_lock);
}

static inline bool
xa_empty(const struct xarray *xa)
{
	return xtree_empty(&xa->tree);
}

static inline bool
xa_marked(const struct xarray *xa, xa_mark_t mark)
{
	return xtree_marked(&xa->tree, mark);
}

#define xa_destroy	xport_xa_destroy
#define xa_load		xport_xa_load
#define xa_insert	xport_xa_insert
#define xa_alloc	xport_xa_alloc
#define xa_erase	xport_xa_erase
#define xa_find		xport_xa_find
#define xa_get_mark	xport_xa_get_mark
#define xa_set_mark	xport_xa_set_mark
#define xa_clear_mark	xport_xa_clear_mark

/* Forget all entries. */
void	 xport_xa_destroy(struct xarray *xa);
void	*xport_xa_load(struct xarray *xa, unsigned long index);
/* 0, -EBUSY if there is an entry, or -ENOMEM. */
int	 xport_xa_insert(struct xarray *xa, unsigned long index, void *entry,
	    gfp_t gfp);
/* Insert at the lowest free index; 0, -EBUSY if there is none, -ENOMEM. */
int	 xport_xa_alloc(struct xarray *xa, u32 *id, void *entry,
	    struct xa_limit limit, gfp_t gfp);
void	*xport_xa_erase(struct xarray *xa, unsigned long index);
/* The first entry from *index to max with the mark, or XA_PRESENT. */
void	*xport_xa_find(struct xarray *xa, unsigned long *index,
	    unsigned long max, xa_mark_t mark);
bool	 xport_xa_get_mark(struct xarray *xa, unsigned long index,
	    xa_mark_t mark);
/* These do nothing where there is no entry. */
void	 xport_xa_set_mark(struct xarray *xa, unsigned long index,
	    xa_mark_t mark);
void	 xport_xa_clear_mark(struct xarray *xa, unsigned long index,
	    xa_mark_t mark);

static inline void *
xport_xa_find_after(struct xarray *xa, unsigned long *index)
{
	if (*index == ULONG_MAX)
		return NULL;
	++*index;
	return xa_find(xa, index, ULONG_MAX, XA_PRESENT);
}

#define xa_for_each(xa, index, entry)					\
	for ((index) = 0,						\
	    (entry) = xa_find(xa, &(index), ULONG_MAX, XA_PRESENT);	\
	    (entry) != NULL;						\
	    (entry) = xport_xa_find_after(xa, &(index)))

/*
 * A place in an xarray.
 */
struct xa_state {
	struct xarray	*xa;
	unsigned long	 xa_index;
};

#define XA_STATE(name, array, index)					\
	struct xa_state name = { .xa = (array), .xa_index = (index) }

#define xas_lock(xas)		xa_lock((xas)->xa)
#define xas_unlock(xas)		xa_unlock((xas)->xa)

static inline void *
xport_xas_find_marked(struct xa_state *xas, unsigned long max, xa_mark_t mark)
{
	return xport_xtree_find(&xas->xa->tree, &xas->xa_index, max, mark);
}

static inline void *
xport_xas_next_marked(struct xa_state *xas, unsigned long max, xa_mark_t mark)
{
	if (xas->xa_index >= max)
		return NULL;
	xas->xa_index++;
	return xport_xas_find_marked(xas, max, mark);
}

/* Under the lock or rcu_read_lock. */
#define xas_for_each_marked(xas, entry, max, mark)			\
	for ((entry) = xport_xas_find_marked(xas, max, mark);		\
	    (entry) != NULL;						\
	    (entry) = xport_xas_next_marked(xas, max, mark))

/* Under the lock. */
static inline void
xas_clear_mark(struct xa_state *xas, xa_mark_t mark)
{
	(void)xport_xtree_clear_mark(&xas->xa->tree, xas->xa_index, mark);
}

#endif /* _PORT_LINUX_XARRAY_H_ */
