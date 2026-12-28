/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "os.h"
#include <linux/list_lru.h>

int
list_lru_init(struct list_lru *l)
{

	spin_lock_init(&l->lock);
	INIT_LIST_HEAD(&l->one.list);
	l->one.nr = 0;
	return 0;
}

void
list_lru_destroy(struct list_lru *l)
{

	if (l->one.nr != 0)
		os_panic("lru list destroyed with %lu items on it",
		    l->one.nr);
}

/*
 * False if the item is on a list already, be it this one or another.
 */
bool
list_lru_add_obj(struct list_lru *l, struct list_head *item)
{
	bool added;

	spin_lock(&l->lock);
	added = list_empty(item);
	if (added) {
		list_add_tail(item, &l->one.list);
		WRITE_ONCE(l->one.nr, l->one.nr + 1);
	}
	spin_unlock(&l->lock);
	return added;
}

bool
list_lru_del_obj(struct list_lru *l, struct list_head *item)
{
	bool deleted;

	spin_lock(&l->lock);
	deleted = !list_empty(item);
	if (deleted)
		list_lru_isolate(&l->one, item);
	spin_unlock(&l->lock);
	return deleted;
}

void
list_lru_isolate(struct list_lru_one *one, struct list_head *item)
{

	list_del_init(item);
	WRITE_ONCE(one->nr, one->nr - 1);
}

void
list_lru_isolate_move(struct list_lru_one *one, struct list_head *item,
    struct list_head *to)
{

	list_move(item, to);
	WRITE_ONCE(one->nr, one->nr - 1);
}

unsigned long
list_lru_count(struct list_lru *l)
{

	return READ_ONCE(l->one.nr);
}

/*
 * Show the callback each item once at most, however many are asked for:
 * those it rotates go to the end, and there were nr of them to begin with.
 */
unsigned long
list_lru_walk(struct list_lru *l, list_lru_walk_cb cb, void *arg,
    unsigned long want)
{
	struct list_head *item, *next;
	unsigned long removed = 0;

	spin_lock(&l->lock);
	if (want > l->one.nr)
		want = l->one.nr;
	for (item = l->one.list.next; want > 0; item = next, want--) {
		next = item->next;
		switch (cb(item, &l->one, arg)) {
		case LRU_REMOVED:
			removed++;
			break;
		case LRU_ROTATE:
			list_move_tail(item, &l->one.list);
			break;
		case LRU_SKIP:
			break;
		}
	}
	spin_unlock(&l->lock);
	return removed;
}

unsigned long
list_lru_shrink_walk(struct list_lru *l, struct shrink_control *sc,
    list_lru_walk_cb cb, void *arg)
{

	return list_lru_walk(l, cb, arg, sc->nr_to_scan);
}
