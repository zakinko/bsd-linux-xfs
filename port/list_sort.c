/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/list.h>
#include <linux/list_sort.h>

/*
 * Merge two chains linked by next, ended by NULL.  Everything in a came
 * before everything in b, so a goes first when they are equal.
 */
static struct list_head *
merge(void *priv, list_cmp_func_t cmp, struct list_head *a,
    struct list_head *b)
{
	struct list_head *head, **tail = &head;

	while (a != NULL && b != NULL) {
		if (cmp(priv, a, b) <= 0) {
			*tail = a;
			tail = &a->next;
			a = a->next;
		} else {
			*tail = b;
			tail = &b->next;
			b = b->next;
		}
	}
	*tail = a != NULL ? a : b;
	return head;
}

/* Make a circular list, with its prev pointers, of a chain. */
static void
relink(struct list_head *head, struct list_head *chain)
{
	struct list_head *prev = head;

	for (; chain != NULL; chain = chain->next) {
		prev->next = chain;
		chain->prev = prev;
		prev = chain;
	}
	prev->next = head;
	head->prev = prev;
}

/*
 * Counting in binary: run[i] is empty or a sorted chain of 2^i entries, all
 * of which came before those in run[i - 1].  An entry is added as a one is,
 * with a merge for each carry.  There cannot be more entries than addresses,
 * so the last run is never carried out of.
 */
void
xport_list_sort(void *priv, struct list_head *head, list_cmp_func_t cmp)
{
	struct list_head *run[BITS_PER_LONG] = { NULL };
	struct list_head *chain, *next, *e;
	int i;

	if (list_empty(head) || head->next == head->prev)
		return;

	head->prev->next = NULL;
	for (e = head->next; e != NULL; e = next) {
		next = e->next;
		e->next = NULL;
		chain = e;
		for (i = 0; run[i] != NULL; i++) {
			chain = merge(priv, cmp, run[i], chain);
			run[i] = NULL;
		}
		run[i] = chain;
	}

	chain = NULL;
	for (i = 0; i < BITS_PER_LONG; i++)
		if (run[i] != NULL)
			chain = merge(priv, cmp, run[i], chain);
	relink(head, chain);
}
