/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LIST_H_
#define _PORT_LINUX_LIST_H_

#include <linux/container_of.h>
#include <linux/types.h>

/*
 * Doubly linked circular lists.
 */
#undef LIST_HEAD_INIT
#define LIST_HEAD_INIT(name)	{ &(name), &(name) }
#undef LIST_HEAD
#define LIST_HEAD(name)		struct list_head name = LIST_HEAD_INIT(name)

/*
 * list_empty may be asked without the lock, so the one word it looks at is
 * written and read whole.
 */
static inline void
INIT_LIST_HEAD(struct list_head *h)
{
	__atomic_store_n(&h->next, h, __ATOMIC_RELAXED);
	h->prev = h;
}

static inline bool
list_empty(const struct list_head *h)
{
	return __atomic_load_n(&h->next, __ATOMIC_RELAXED) == h;
}

/* Make a and b neighbours. */
static inline void
xport_list_join(struct list_head *a, struct list_head *b)
{
	b->prev = a;
	__atomic_store_n(&a->next, b, __ATOMIC_RELAXED);
}

static inline void
list_add(struct list_head *n, struct list_head *h)
{
	xport_list_join(n, h->next);
	xport_list_join(h, n);
}

static inline void
list_add_tail(struct list_head *n, struct list_head *h)
{
	xport_list_join(h->prev, n);
	xport_list_join(n, h);
}

/*
 * The pointers left behind lead nowhere, so that using the entry after it
 * was taken off the list is caught.
 */
#define XPORT_LIST_DEAD		((struct list_head *)(uintptr_t)0x10d)

static inline void
list_del(struct list_head *e)
{
	xport_list_join(e->prev, e->next);
	__atomic_store_n(&e->next, XPORT_LIST_DEAD, __ATOMIC_RELAXED);
	e->prev = XPORT_LIST_DEAD;
}

/*
 * The store to next comes last and pairs with list_empty_careful.
 */
static inline void
list_del_init(struct list_head *e)
{
	xport_list_join(e->prev, e->next);
	__atomic_store_n(&e->prev, e, __ATOMIC_RELAXED);
	__atomic_store_n(&e->next, e, __ATOMIC_RELEASE);
}

/*
 * Without the lock: true only once list_del_init is through with e, if that
 * is the only thing others do to it.
 */
static inline bool
list_empty_careful(const struct list_head *h)
{
	const struct list_head *next;

	next = __atomic_load_n(&h->next, __ATOMIC_ACQUIRE);
	return next == h && next == __atomic_load_n(&h->prev, __ATOMIC_RELAXED);
}

static inline void
list_move(struct list_head *e, struct list_head *h)
{
	xport_list_join(e->prev, e->next);
	list_add(e, h);
}

static inline void
list_move_tail(struct list_head *e, struct list_head *h)
{
	xport_list_join(e->prev, e->next);
	list_add_tail(e, h);
}

static inline bool
list_is_last(const struct list_head *e, const struct list_head *h)
{
	return e->next == h;
}

/*
 * n takes the place of old, which becomes an empty list.
 */
static inline void
list_replace_init(struct list_head *old, struct list_head *n)
{
	if (list_empty(old)) {
		INIT_LIST_HEAD(n);
		return;
	}
	xport_list_join(old->prev, n);
	xport_list_join(n, old->next);
	INIT_LIST_HEAD(old);
}

/*
 * Put everything on list behind prev.  The head of list itself is not
 * touched, and only the _init versions leave it usable.
 */
static inline void
xport_list_splice(struct list_head *list, struct list_head *prev)
{
	struct list_head *next = prev->next;

	if (list_empty(list))
		return;
	xport_list_join(list->prev, next);
	xport_list_join(prev, list->next);
}

static inline void
list_splice(struct list_head *list, struct list_head *h)
{
	xport_list_splice(list, h);
}

static inline void
list_splice_tail(struct list_head *list, struct list_head *h)
{
	xport_list_splice(list, h->prev);
}

static inline void
list_splice_init(struct list_head *list, struct list_head *h)
{
	xport_list_splice(list, h);
	INIT_LIST_HEAD(list);
}

static inline void
list_splice_tail_init(struct list_head *list, struct list_head *h)
{
	xport_list_splice(list, h->prev);
	INIT_LIST_HEAD(list);
}

#define list_entry(p, type, m)		container_of(p, type, m)
#define list_first_entry(h, type, m)	list_entry((h)->next, type, m)
#define list_last_entry(h, type, m)	list_entry((h)->prev, type, m)
#define list_next_entry(e, m)						\
	list_entry((e)->m.next, __typeof__(*(e)), m)
#define list_prev_entry(e, m)						\
	list_entry((e)->m.prev, __typeof__(*(e)), m)
#define list_entry_is_head(e, h, m)	(&(e)->m == (h))

/* next (or prev) is read once: the list may change if it is not locked. */
#define xport_list_or_null(h, dir, type, m) ({				\
	struct list_head *xport_h = (h);				\
	struct list_head *xport_e =					\
	    __atomic_load_n(&xport_h->dir, __ATOMIC_RELAXED);		\
	xport_e != xport_h ? list_entry(xport_e, type, m) : NULL;	\
})
#define list_first_entry_or_null(h, type, m)				\
	xport_list_or_null(h, next, type, m)
#define list_last_entry_or_null(h, type, m)				\
	xport_list_or_null(h, prev, type, m)

#define list_for_each_safe(p, n, h)					\
	for ((p) = (h)->next, (n) = (p)->next; (p) != (h);		\
	    (p) = (n), (n) = (p)->next)

#define list_for_each_entry(e, h, m)					\
	for ((e) = list_first_entry(h, __typeof__(*(e)), m);		\
	    !list_entry_is_head(e, h, m);				\
	    (e) = list_next_entry(e, m))

#define list_for_each_entry_reverse(e, h, m)				\
	for ((e) = list_last_entry(h, __typeof__(*(e)), m);		\
	    !list_entry_is_head(e, h, m);				\
	    (e) = list_prev_entry(e, m))

#define list_for_each_entry_safe(e, n, h, m)				\
	for ((e) = list_first_entry(h, __typeof__(*(e)), m),		\
	    (n) = list_next_entry(e, m);				\
	    !list_entry_is_head(e, h, m);				\
	    (e) = (n), (n) = list_next_entry(n, m))

/*
 * Lists whose head is one pointer, for hash tables.
 */
#define INIT_HLIST_HEAD(h)	((void)((h)->first = NULL))

static inline void
INIT_HLIST_NODE(struct hlist_node *e)
{
	e->next = NULL;
	e->pprev = NULL;
}

static inline void
hlist_add_head(struct hlist_node *n, struct hlist_head *h)
{
	n->next = h->first;
	if (n->next != NULL)
		n->next->pprev = &n->next;
	n->pprev = &h->first;
	h->first = n;
}

/* Does nothing if e is on no list. */
static inline void
hlist_del_init(struct hlist_node *e)
{
	if (e->pprev == NULL)
		return;
	*e->pprev = e->next;
	if (e->next != NULL)
		e->next->pprev = e->pprev;
	INIT_HLIST_NODE(e);
}

#define xport_hlist_entry(p, type, m) ({				\
	struct hlist_node *xport_p = (p);				\
	xport_p != NULL ? container_of(xport_p, type, m) : NULL;	\
})

#define hlist_for_each_entry(e, h, m)					\
	for ((e) = xport_hlist_entry((h)->first, __typeof__(*(e)), m);	\
	    (e) != NULL;						\
	    (e) = xport_hlist_entry((e)->m.next, __typeof__(*(e)), m))

/* n is a struct hlist_node *. */
#define hlist_for_each_entry_safe(e, n, h, m)				\
	for ((e) = xport_hlist_entry((h)->first, __typeof__(*(e)), m);	\
	    (e) != NULL && ((n) = (e)->m.next, true);			\
	    (e) = xport_hlist_entry(n, __typeof__(*(e)), m))

#endif /* _PORT_LINUX_LIST_H_ */
