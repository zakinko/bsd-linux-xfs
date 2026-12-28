/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Wait queues.  An entry is on its thread's stack, and the thread takes the
 * queue's lock before it leaves, so entries and their tasks are there for as
 * long as a waker holds that lock.
 */

#include "os.h"
#include <linux/wait.h>

static void
wq_insert_first(struct wait_queue_head *q, struct wait_queue_entry *e)
{

	e->prev = NULL;
	e->next = q->first;
	if (q->first != NULL)
		q->first->prev = e;
	else
		q->last = e;
	WRITE_ONCE(q->first, e);
	e->queued = true;
}

static void
wq_insert_last(struct wait_queue_head *q, struct wait_queue_entry *e)
{

	e->next = NULL;
	e->prev = q->last;
	if (q->last != NULL)
		q->last->next = e;
	else
		WRITE_ONCE(q->first, e);
	q->last = e;
	e->queued = true;
}

static void
wq_unlink(struct wait_queue_head *q, struct wait_queue_entry *e)
{

	if (!e->queued)
		return;
	if (e->prev != NULL)
		e->prev->next = e->next;
	else
		WRITE_ONCE(q->first, e->next);
	if (e->next != NULL)
		e->next->prev = e->prev;
	else
		q->last = e->prev;
	e->queued = false;
}

void
xport_wq_init(struct wait_queue_head *q)
{

	spin_lock_init(&q->lock);
	q->first = NULL;
	q->last = NULL;
}

/*
 * The exclusive ones go behind the others, so that a wake_up gets to all of
 * those before it stops, and to the exclusive ones in turn.
 */
void
xport_wq_add(struct wait_queue_head *q, struct wait_queue_entry *e,
    bool exclusive)
{

	e->exclusive = exclusive;
	spin_lock(&q->lock);
	if (exclusive)
		wq_insert_last(q, e);
	else
		wq_insert_first(q, e);
	spin_unlock(&q->lock);
}

void
xport_wq_remove(struct wait_queue_head *q, struct wait_queue_entry *e)
{

	spin_lock(&q->lock);
	wq_unlink(q, e);
	spin_unlock(&q->lock);
}

void
xport_wq_prepare(struct wait_queue_head *q, struct wait_queue_entry *e,
    unsigned int state)
{

	spin_lock(&q->lock);
	if (!e->queued)
		wq_insert_first(q, e);
	xport_set_state(state);
	spin_unlock(&q->lock);
	smp_mb();		/* for waitqueue_active */
}

void
xport_wq_finish(struct wait_queue_head *q, struct wait_queue_entry *e)
{

	xport_set_state(TASK_RUNNING);
	xport_wq_remove(q, e);
}

/*
 * Wake every waiter that is not exclusive and "nexclusive" that are, or all
 * if that is 0.  One that was awake already does not count.
 */
void
xport_wq_wake(struct wait_queue_head *q, unsigned int nexclusive)
{
	struct wait_queue_entry *e, *next;

	spin_lock(&q->lock);
	for (e = q->first; e != NULL; e = next) {
		next = e->next;
		if (!wake_up_process(e->task))
			continue;
		if (e->autoremove)
			wq_unlink(q, e);
		if (e->exclusive && nexclusive != 0 && --nexclusive == 0)
			break;
	}
	spin_unlock(&q->lock);
}

/*
 * The queues for wake_up_bit and wake_up_var.  Their users look again after
 * each wakeup, so it does no harm to share one.
 */
#define WAIT_TABLE_SHIFT	6

static struct wait_queue_head wait_table[1U << WAIT_TABLE_SHIFT];

struct wait_queue_head *
xport_wait_table(const void *p, unsigned int bit)
{
	uint64_t key = (uint64_t)(uintptr_t)p + bit;

	/* 2^64 divided by the golden ratio spreads neighbours apart. */
	key *= 0x9e3779b97f4a7c15ULL;
	return &wait_table[key >> (64 - WAIT_TABLE_SHIFT)];
}
