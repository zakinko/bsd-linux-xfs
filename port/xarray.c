/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/errno.h>
#include <linux/rcupdate.h>
#include <linux/xarray.h>

void
xport_xa_destroy(struct xarray *xa)
{
	xa_lock(xa);
	xport_xtree_destroy(&xa->tree);
	xa_unlock(xa);
}

void *
xport_xa_load(struct xarray *xa, unsigned long index)
{
	void *entry;

	os_rcu_enter();
	entry = xport_xtree_load(&xa->tree, index);
	os_rcu_exit();
	return entry;
}

/*
 * Called with the lock.  If s has not enough nodes for an insertion at index,
 * drop the lock to allocate one, take it again and return -EAGAIN: the
 * caller has to look again at all it knew.
 */
static int
get_node(struct xarray *xa, unsigned long index, struct xtree_spare *s,
    gfp_t gfp)
{
	struct xtree_node *n;

	if (s->count >= xport_xtree_need(&xa->tree, index))
		return 0;
	xa_unlock(xa);
	n = xport_xtree_node_alloc(gfp);
	if (n != NULL)
		xport_xtree_spare_put(s, n);
	xa_lock(xa);
	return n != NULL ? -EAGAIN : -ENOMEM;
}

int
xport_xa_insert(struct xarray *xa, unsigned long index, void *entry, gfp_t gfp)
{
	struct xtree_spare s = { NULL, 0 };
	int error;

	xa_lock(xa);
	do {
		error = get_node(xa, index, &s, gfp);
	} while (error == -EAGAIN);
	if (error == 0)
		error = xport_xtree_insert(&xa->tree, index, entry, &s);
	xa_unlock(xa);
	xport_xtree_spare_free(&s);
	return error == -EEXIST ? -EBUSY : error;
}

/*
 * Walk from the start for each: XFS has one entry for each mounted file
 * system, so there are few.
 */
static int
find_free(struct xarray *xa, struct xa_limit limit, u32 *id)
{
	u32 i;

	for (i = limit.min; xport_xtree_load(&xa->tree, i) != NULL; i++)
		if (i >= limit.max)
			return -EBUSY;
	*id = i;
	return 0;
}

int
xport_xa_alloc(struct xarray *xa, u32 *id, void *entry, struct xa_limit limit,
    gfp_t gfp)
{
	struct xtree_spare s = { NULL, 0 };
	u32 i = 0;
	int error;

	xa_lock(xa);
	do {
		error = find_free(xa, limit, &i);
		if (error == 0)
			error = get_node(xa, i, &s, gfp);
	} while (error == -EAGAIN);
	if (error == 0)
		error = xport_xtree_insert(&xa->tree, i, entry, &s);
	if (error == 0)
		*id = i;
	xa_unlock(xa);
	xport_xtree_spare_free(&s);
	return error;
}

void *
xport_xa_erase(struct xarray *xa, unsigned long index)
{
	void *entry;

	xa_lock(xa);
	entry = xport_xtree_delete(&xa->tree, index);
	xa_unlock(xa);
	return entry;
}

void *
xport_xa_find(struct xarray *xa, unsigned long *index, unsigned long max,
    xa_mark_t mark)
{
	void *entry;

	os_rcu_enter();
	entry = xport_xtree_find(&xa->tree, index, max, mark);
	os_rcu_exit();
	return entry;
}

bool
xport_xa_get_mark(struct xarray *xa, unsigned long index, xa_mark_t mark)
{
	bool on;

	os_rcu_enter();
	on = xport_xtree_get_mark(&xa->tree, index, mark);
	os_rcu_exit();
	return on;
}

void
xport_xa_set_mark(struct xarray *xa, unsigned long index, xa_mark_t mark)
{
	xa_lock(xa);
	(void)xport_xtree_set_mark(&xa->tree, index, mark);
	xa_unlock(xa);
}

void
xport_xa_clear_mark(struct xarray *xa, unsigned long index, xa_mark_t mark)
{
	xa_lock(xa);
	(void)xport_xtree_clear_mark(&xa->tree, index, mark);
	xa_unlock(xa);
}
