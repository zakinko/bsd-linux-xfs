/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "sync_test.h"
#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#define NWORKS	64
#define LOOPS	3000

static struct workqueue_struct *wkq;

/*
 * Never in two threads at once, and once for each time it was queued.
 */
struct item {
	struct work_struct	work;
	atomic_t		running;
	atomic_t		queued;
	atomic_t		ran;
};
static struct item items[NWORKS];

static void
item_work(struct work_struct *w)
{
	struct item *it = (struct item *)(void *)w;

	CHECK(atomic_inc_return(&it->running) == 1);
	atomic_inc(&it->ran);
	CHECK(atomic_dec_return(&it->running) == 0);
}

static void
item_thread(unsigned int n)
{
	struct item *it;
	unsigned int i;

	for (i = 0; i < LOOPS; i++) {
		it = &items[(i * 7 + n) % NWORKS];
		if (queue_work(wkq, &it->work))
			atomic_inc(&it->queued);
		if (i % 100 == 0) {
			(void)flush_work(&it->work);
			CHECK(atomic_read(&it->ran) > 0);
		}
	}
}

static void
items_check(void)
{
	unsigned int i;

	memset(items, 0, sizeof(items));
	for (i = 0; i < NWORKS; i++)
		INIT_WORK(&items[i].work, item_work);
	run_threads(NTHREADS, item_thread);
	flush_workqueue(wkq);
	for (i = 0; i < NWORKS; i++)
		CHECK(atomic_read(&items[i].queued) ==
		    atomic_read(&items[i].ran));
}

/*
 * A work that frees itself, as many of XFS's do.
 */
static atomic_t selfless;

static void
selfless_work(struct work_struct *w)
{

	kfree(w);
	atomic_inc(&selfless);
}

static void
selfless_check(void)
{
	struct work_struct *w;
	unsigned int i;

	atomic_set(&selfless, 0);
	for (i = 0; i < LOOPS; i++) {
		w = kmalloc_obj(*w, GFP_KERNEL | __GFP_NOFAIL);
		INIT_WORK(w, selfless_work);
		CHECK(queue_work(wkq, w));
	}
	flush_workqueue(wkq);
	CHECK(atomic_read(&selfless) == LOOPS);
}

/*
 * One that queues itself: flush waits for one round only, and cancel ends it.
 */
static struct delayed_work again;
static atomic_t again_count;

static void
again_work(struct work_struct *w)
{

	CHECK(to_delayed_work(w) == &again);
	atomic_inc(&again_count);
	(void)queue_delayed_work(wkq, &again, atomic_read(&again_count) % 2);
}

static void
again_check(void)
{
	unsigned int i;
	int n;

	INIT_DELAYED_WORK(&again, again_work);
	atomic_set(&again_count, 0);
	for (i = 0; i < 100; i++) {
		CHECK(!cancel_delayed_work_sync(&again));
		n = atomic_read(&again_count);
		CHECK(queue_delayed_work(wkq, &again, 0));
		(void)flush_delayed_work(&again);
		CHECK(atomic_read(&again_count) > n);
		flush_workqueue(wkq);
		(void)cancel_delayed_work_sync(&again);
		n = atomic_read(&again_count);
		if (i % 10 == 0)
			msleep(3);
		CHECK(n == atomic_read(&again_count));
	}
}

static struct delayed_work late;
static uint64_t late_ran;

static void
late_work(struct work_struct *w)
{

	(void)w;
	WRITE_ONCE(late_ran, os_uptime());
}

static void
late_check(void)
{
	uint64_t start = os_uptime();

	INIT_DELAYED_WORK(&late, late_work);
	late_ran = 0;
	CHECK(queue_delayed_work(wkq, &late, msecs_to_jiffies(30)));
	CHECK(!queue_delayed_work(wkq, &late, 0));
	flush_workqueue(wkq);		/* does not wait for it */
	msleep(60);
	flush_workqueue(wkq);
	CHECK(READ_ONCE(late_ran) - start >= 29000000);

	/* A new time takes the place of the old one. */
	WRITE_ONCE(late_ran, 0);
	CHECK(!mod_delayed_work(wkq, &late, secs_to_jiffies(100)));
	CHECK(mod_delayed_work_on(0, wkq, &late, 0));
	flush_workqueue(wkq);
	CHECK(READ_ONCE(late_ran) != 0);

	WRITE_ONCE(late_ran, 0);
	CHECK(queue_delayed_work(wkq, &late, secs_to_jiffies(100)));
	CHECK(flush_delayed_work(&late));
	CHECK(READ_ONCE(late_ran) != 0);

	WRITE_ONCE(late_ran, 0);
	CHECK(queue_delayed_work(wkq, &late, 1));
	if (cancel_delayed_work_sync(&late))
		CHECK(READ_ONCE(late_ran) == 0);
	CHECK(!flush_delayed_work(&late));
}

/*
 * Works that wait for one another need as many workers: there is a new one
 * whenever all are asleep.
 */
#define CHAIN	40
static struct link {
	struct work_struct	work;
	struct completion	done;
} chain[CHAIN];

static void
chain_work(struct work_struct *w)
{
	struct link *l = (struct link *)(void *)w;

	if (l != &chain[CHAIN - 1])
		wait_for_completion(&l[1].done);
	complete(&l->done);
}

static void
chain_check(void)
{
	unsigned int i;

	for (i = 0; i < CHAIN; i++) {
		INIT_WORK(&chain[i].work, chain_work);
		init_completion(&chain[i].done);
	}
	for (i = 0; i < CHAIN; i++)
		(void)queue_work(wkq, &chain[i].work);
	wait_for_completion(&chain[0].done);
	flush_workqueue(wkq);
}

/*
 * With a limit of one, in the order of queueing.
 */
static unsigned int order_next;
static struct ordered {
	struct work_struct	work;
	unsigned int		number;
} ordered[NWORKS];

static void
order_work(struct work_struct *w)
{
	struct ordered *o = (struct ordered *)(void *)w;

	CHECK(o->number == order_next);
	order_next++;
}

static void
order_check(void)
{
	struct workqueue_struct *q;
	unsigned int i;

	order_next = 0;
	q = alloc_workqueue("order", WQ_UNBOUND, 1);
	CHECK(q != NULL);
	for (i = 0; i < NWORKS; i++) {
		INIT_WORK(&ordered[i].work, order_work);
		ordered[i].number = i;
		CHECK(queue_work(q, &ordered[i].work));
	}
	drain_workqueue(q);
	CHECK(order_next == NWORKS);
	destroy_workqueue(q);
}

/*
 * With no memory at all, a queue that is there goes on.  "More" workers
 * cannot be had, so the chain must be no longer than those that last.
 */
static void
starved_work(struct work_struct *w)
{

	(void)w;
	msleep(1);
	atomic_inc(&selfless);
}

static void
starved_check(void)
{
	static struct work_struct w[NWORKS];
	unsigned int i;

	atomic_set(&selfless, 0);
	for (i = 0; i < NWORKS; i++)
		INIT_WORK(&w[i], starved_work);
	os_user_fail_allocs(1000000);
	for (i = 0; i < NWORKS; i++)
		CHECK(queue_work(wkq, &w[i]));
	flush_workqueue(wkq);
	os_user_fail_allocs(0);
	CHECK(atomic_read(&selfless) == NWORKS);
}

static void
churn_thread(unsigned int n)
{
	struct workqueue_struct *q;
	struct work_struct w;
	unsigned int i;

	for (i = 0; i < 20; i++) {
		q = alloc_workqueue("churn/%u", WQ_PERCPU, (int)(i % 3), n);
		CHECK(q != NULL);
		INIT_WORK_ONSTACK(&w, starved_work);
		CHECK(queue_work(q, &w));
		(void)flush_work(&w);
		destroy_work_on_stack(&w);
		destroy_workqueue(q);
	}
}

void
test_workqueues(void)
{

	wkq = alloc_workqueue("test/%s", WQ_MEM_RECLAIM | WQ_PERCPU |
	    WQ_FREEZABLE, 0, "sync");
	CHECK(wkq != NULL);
	items_check();
	selfless_check();
	again_check();
	late_check();
	chain_check();
	starved_check();
	order_check();
	run_threads(4, churn_thread);
	destroy_workqueue(wkq);
}
