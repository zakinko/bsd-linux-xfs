/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LIST_LRU_H_
#define _PORT_LINUX_LIST_LRU_H_

#include <linux/types.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/shrinker.h>

/*
 * A list of things not in use, the longest unused first.
 */
struct list_lru_one {
	struct list_head	list;
	unsigned long		nr;
};

struct list_lru {
	spinlock_t		lock;
	struct list_lru_one	one;
};

/*
 * What to do with an item.  The callback is called with the list's lock held.
 * For LRU_REMOVED it has taken the item off, with one of the two functions
 * below.
 */
enum lru_status {
	LRU_REMOVED,
	LRU_ROTATE,		/* give it another turn */
	LRU_SKIP,
};

typedef enum lru_status (*list_lru_walk_cb)(struct list_head *,
	    struct list_lru_one *, void *);

#define list_lru_init		xport_list_lru_init
#define list_lru_destroy	xport_list_lru_destroy
#define list_lru_add_obj	xport_list_lru_add_obj
#define list_lru_del_obj	xport_list_lru_del_obj
#define list_lru_isolate	xport_list_lru_isolate
#define list_lru_isolate_move	xport_list_lru_isolate_move
#define list_lru_count		xport_list_lru_count
#define list_lru_walk		xport_list_lru_walk
#define list_lru_shrink_walk	xport_list_lru_shrink_walk
#define list_lru_shrink_count(l, sc)	((void)(sc), list_lru_count(l))

int	 list_lru_init(struct list_lru *);
void	 list_lru_destroy(struct list_lru *);
bool	 list_lru_add_obj(struct list_lru *, struct list_head *);
bool	 list_lru_del_obj(struct list_lru *, struct list_head *);
void	 list_lru_isolate(struct list_lru_one *, struct list_head *);
void	 list_lru_isolate_move(struct list_lru_one *, struct list_head *,
	    struct list_head *);
unsigned long list_lru_count(struct list_lru *);

/* Both return how many the callback removed. */
unsigned long list_lru_walk(struct list_lru *, list_lru_walk_cb, void *,
	    unsigned long);
unsigned long list_lru_shrink_walk(struct list_lru *, struct shrink_control *,
	    list_lru_walk_cb, void *);

#endif /* _PORT_LINUX_LIST_LRU_H_ */
