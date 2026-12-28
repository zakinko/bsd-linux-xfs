/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LLIST_H_
#define _PORT_LINUX_LLIST_H_

#include <linux/container_of.h>
#include <linux/types.h>

/*
 * A stack that any number may push to and empty without a lock, in any
 * context.  Entries come off all at once, the last one added first.
 */
struct llist_node {
	struct llist_node *next;
};

struct llist_head {
	struct llist_node *first;
};

static inline void
init_llist_head(struct llist_head *h)
{
	__atomic_store_n(&h->first, NULL, __ATOMIC_RELAXED);
}

static inline bool
llist_empty(const struct llist_head *h)
{
	return __atomic_load_n(&h->first, __ATOMIC_RELAXED) == NULL;
}

/*
 * True if the list was empty.  The caller then often starts the work that
 * empties it, so this orders memory both ways.
 */
static inline bool
llist_add(struct llist_node *n, struct llist_head *h)
{
	struct llist_node *first;

	first = __atomic_load_n(&h->first, __ATOMIC_RELAXED);
	do {
		n->next = first;
	} while (!__atomic_compare_exchange_n(&h->first, &first, n, true,
	    __ATOMIC_SEQ_CST, __ATOMIC_RELAXED));
	return first == NULL;
}

static inline struct llist_node *
llist_del_all(struct llist_head *h)
{
	return __atomic_exchange_n(&h->first, NULL, __ATOMIC_SEQ_CST);
}

#define llist_entry(p, type, m)		container_of(p, type, m)

#define xport_llist_entry(p, type, m) ({				\
	struct llist_node *xport_p = (p);				\
	xport_p != NULL ? llist_entry(xport_p, type, m) : NULL;		\
})

/* p is what llist_del_all gave; e may be freed in the loop. */
#define llist_for_each_entry_safe(e, n, p, m)				\
	for ((e) = xport_llist_entry(p, __typeof__(*(e)), m);		\
	    (e) != NULL && ((n) = xport_llist_entry((e)->m.next,	\
	    __typeof__(*(e)), m), true);				\
	    (e) = (n))

#endif /* _PORT_LINUX_LLIST_H_ */
