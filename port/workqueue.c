/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Work queues.
 *
 * One spin lock, wkq_lock, guards every queue, every work and every worker.
 * It is held for a few list operations at a time.
 *
 * A queue has workers of its own.  Those it is made with are there for good
 * and never ask for memory, so the queue goes on without any.  More come when
 * works pile up behind ones that sleep, and go when there is nothing to do.
 * They are made by a thread for all the queues, the manager, because making
 * one may have to wait for memory and a worker must not.  Another thread, the
 * timer, queues delayed works when their time has come; it needs no memory
 * either.  The two exist as long as there is a queue.
 */

#include "os.h"
#include "report.h"
#include <linux/jiffies.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>
#include <linux/printk.h>
#include <linux/slab.h>
#include <linux/smp.h>

#define NSEC_PER_MSEC		1000000ULL

#define DEFAULT_WORKERS		256	/* the limit, if none is given */
#define LASTING_WORKERS		2	/* if the limit allows it */

/*
 * With fewer workers than CPUs a queue gets another as soon as all of them
 * are busy.  After that they are most likely waiting for something, and one
 * comes only when nothing was taken off the queue for this long.
 */
#define STALL_NSEC		(10 * NSEC_PER_MSEC)
#define IDLE_NSEC		(10000 * NSEC_PER_MSEC)
#define RETRY_NSEC		(100 * NSEC_PER_MSEC)
#define NEVER			UINT64_MAX

enum work_state {
	WORK_IDLE,
	WORK_DELAYED,		/* in "delayed" */
	WORK_QUEUED,		/* in its queue's "works" */
};

struct worker {
	struct worker		*next;		/* wkq->workers or retired */
	struct workqueue_struct	*wkq;
	os_thread_t		 thread;
	bool			 lasting;

	/*
	 * What it is running.  The work may be gone by now, and another one
	 * in its place, so it is only compared and never looked into.
	 */
	const struct work_struct *work;
	work_func_t		 func;
	uint64_t		 seq;
};

struct workqueue_struct {
	struct workqueue_struct	*next;		/* in "queues" */
	struct work_struct	*first;		/* in the order of seq */
	struct work_struct	*last;
	struct worker		*workers;
	struct worker		*retired;	/* to be joined */
	unsigned int		 nworkers;	/* also those being made */
	unsigned int		 making;
	unsigned int		 idle;
	unsigned int		 limit;
	uint64_t		 next_seq;
	uint64_t		 last_progress;	/* os_uptime */
	bool			 dying;
	os_cv_t			 more;		/* idle workers wait here */
	os_cv_t			 done;		/* and those who flush here */
	char			 name[32];
};

static DEFINE_SPINLOCK(wkq_lock);
static struct workqueue_struct *queues;
static struct delayed_work *delayed;		/* the soonest first */
static struct delayed_work *delayed_last;

/* The two threads, and what makes and ends them. */
static DEFINE_MUTEX(service_mutex);
static unsigned int service_users;
static bool service_ending;
static os_thread_t manager_thread, timer_thread;
static os_cv_t manager_cv, timer_cv;

/*
 * Lists.
 */

static void
works_append(struct workqueue_struct *q, struct work_struct *w)
{

	w->next = NULL;
	w->prev = q->last;
	if (q->last != NULL)
		q->last->next = w;
	else
		q->first = w;
	q->last = w;
}

static void
works_unlink(struct workqueue_struct *q, struct work_struct *w)
{

	if (w->prev != NULL)
		w->prev->next = w->next;
	else
		q->first = w->next;
	if (w->next != NULL)
		w->next->prev = w->prev;
	else
		q->last = w->prev;
	w->next = w->prev = NULL;
}

/*
 * Most have the same delay, so look for the place from the end.
 */
static void
delayed_insert(struct delayed_work *d)
{
	struct delayed_work *before = delayed_last;

	while (before != NULL && before->when > d->when)
		before = before->prev;
	d->prev = before;
	d->next = before != NULL ? before->next : delayed;
	if (d->next != NULL)
		d->next->prev = d;
	else
		delayed_last = d;
	if (before != NULL)
		before->next = d;
	else
		delayed = d;
}

static void
delayed_unlink(struct delayed_work *d)
{

	if (d->prev != NULL)
		d->prev->next = d->next;
	else
		delayed = d->next;
	if (d->next != NULL)
		d->next->prev = d->prev;
	else
		delayed_last = d->prev;
	d->next = d->prev = NULL;
}

/*
 * Who is doing what.
 */

/*
 * The worker that runs this work.  A work that was freed and made again as
 * another one is not the same, even at the same address.
 */
static const struct worker *
work_runner(const struct work_struct *w)
{
	const struct worker *k;

	if (w->wq == NULL)
		return NULL;
	for (k = w->wq->workers; k != NULL; k = k->next)
		if (k->work == w && k->func == w->func)
			return k;
	return NULL;
}

static struct work_struct *
next_runnable(const struct workqueue_struct *q)
{
	struct work_struct *w;

	for (w = q->first; w != NULL; w = w->next)
		if (work_runner(w) == NULL)
			return w;
	return NULL;
}

/*
 * Nothing that was queued before "seq" was handed out is left.
 */
static bool
done_before(const struct workqueue_struct *q, uint64_t seq)
{
	const struct worker *k;

	if (q->first != NULL && q->first->seq < seq)
		return false;
	for (k = q->workers; k != NULL; k = k->next)
		if (k->work != NULL && k->seq < seq)
			return false;
	return true;
}

static bool
wants_worker(const struct workqueue_struct *q)
{

	return q->idle == 0 && q->nworkers < q->limit && !q->dying &&
	    next_runnable(q) != NULL;
}

/*
 * Queueing.
 */

static void
enqueue(struct workqueue_struct *q, struct work_struct *w)
{

	if (q->dying)
		os_panic("work queued to %s, which is being destroyed",
		    q->name);
	if (q->first == NULL)
		q->last_progress = os_uptime();
	w->wq = q;
	w->seq = q->next_seq++;
	w->state = WORK_QUEUED;
	works_append(q, w);
	if (q->idle > 0)
		os_cv_signal(&q->more);
	else if (q->nworkers < q->limit)
		os_cv_signal(&manager_cv);
}

/*
 * Take it off whatever list it is on.  Returns whether it was on any.
 */
static bool
dequeue(struct work_struct *w)
{
	enum work_state was = w->state;

	if (was == WORK_QUEUED) {
		works_unlink(w->wq, w);
		os_cv_broadcast(&w->wq->done);
	} else if (was == WORK_DELAYED)
		delayed_unlink((struct delayed_work *)(void *)
		    ((char *)w - offsetof(struct delayed_work, work)));
	w->state = WORK_IDLE;
	return was != WORK_IDLE;
}

static void
enqueue_later(struct workqueue_struct *q, struct delayed_work *d,
    unsigned long ticks)
{
	uint64_t nsec;

	if (ticks == 0) {
		enqueue(q, &d->work);
		return;
	}
	if (__builtin_mul_overflow((uint64_t)ticks, XPORT_TICK_NSEC, &nsec) ||
	    __builtin_add_overflow(os_uptime(), nsec, &d->when))
		d->when = NEVER;
	d->work.wq = q;
	d->work.state = WORK_DELAYED;
	delayed_insert(d);
	if (delayed == d)
		os_cv_signal(&timer_cv);
}

/*
 * Workers.
 */

static void
worker_run(struct worker *k, struct work_struct *w)
{
	struct workqueue_struct *q = k->wkq;

	works_unlink(q, w);
	w->state = WORK_IDLE;
	k->work = w;
	k->func = w->func;
	k->seq = w->seq;
	q->last_progress = os_uptime();
	if (wants_worker(q))
		os_cv_signal(&manager_cv);
	spin_unlock(&wkq_lock);

	k->func(w);

	spin_lock(&wkq_lock);
	k->work = NULL;
	os_cv_broadcast(&q->done);
}

/*
 * Returns false if there was nothing to do for so long that the worker may
 * go.
 */
static bool
worker_idle(struct worker *k)
{
	struct workqueue_struct *q = k->wkq;
	bool woken = true;

	q->idle++;
	if (k->lasting)
		os_cv_wait(&q->more, &wkq_lock.os);
	else
		woken = os_cv_timedwait(&q->more, &wkq_lock.os, IDLE_NSEC);
	q->idle--;
	return woken || next_runnable(q) != NULL;
}

static void
worker_retire(struct worker *k)
{
	struct workqueue_struct *q = k->wkq;
	struct worker **kp;

	for (kp = &q->workers; *kp != k; kp = &(*kp)->next)
		;
	*kp = k->next;
	k->next = q->retired;
	q->retired = k;
	q->nworkers--;
	os_cv_signal(&manager_cv);
	os_cv_broadcast(&q->done);
}

static void
worker_main(void *arg)
{
	struct worker *k = arg;
	struct work_struct *w;

	spin_lock(&wkq_lock);
	for (;;) {
		w = next_runnable(k->wkq);
		if (w != NULL)
			worker_run(k, w);
		else if (k->wkq->dying || !worker_idle(k))
			break;
	}
	worker_retire(k);
	spin_unlock(&wkq_lock);
}

/*
 * The caller has counted it in nworkers and in making.  It keeps the retired
 * worker from being joined before os_thread_create is done with it.
 */
static int
worker_make(struct workqueue_struct *q, bool lasting)
{
	struct worker *k;
	int error;

	k = kzalloc_obj(*k, GFP_KERNEL);
	if (k == NULL)
		return ENOMEM;
	k->wkq = q;
	k->lasting = lasting;
	spin_lock(&wkq_lock);
	k->next = q->workers;
	q->workers = k;
	spin_unlock(&wkq_lock);
	error = os_thread_create(&k->thread, worker_main, k, q->name);
	if (error == 0)
		return 0;

	spin_lock(&wkq_lock);
	q->nworkers++;		/* worker_retire takes one off, */
	worker_retire(k);
	q->retired = k->next;	/* and there is nothing to join */
	spin_unlock(&wkq_lock);
	kfree(k);
	return error;
}

static int
worker_add(struct workqueue_struct *q, bool lasting)
{
	int error;

	spin_lock(&wkq_lock);
	q->nworkers++;
	q->making++;
	spin_unlock(&wkq_lock);
	error = worker_make(q, lasting);
	spin_lock(&wkq_lock);
	if (error != 0)
		q->nworkers--;
	q->making--;
	os_cv_broadcast(&q->done);
	spin_unlock(&wkq_lock);
	return error;
}

static void
workers_join(struct worker *k)
{
	struct worker *next;

	for (; k != NULL; k = next) {
		next = k->next;
		os_thread_join(&k->thread);
		kfree(k);
	}
}

/*
 * The manager.
 */

/*
 * A queue with something to do for the manager.  If it is not time yet,
 * "when" becomes the time at which to look again.
 */
static struct workqueue_struct *
queue_in_need(uint64_t now, uint64_t *when)
{
	struct workqueue_struct *q;
	uint64_t due;

	for (q = queues; q != NULL; q = q->next) {
		if (q->making > 0 || q->dying)
			continue;
		if (q->retired != NULL)
			return q;
		if (!wants_worker(q))
			continue;
		due = q->last_progress + STALL_NSEC;
		if (q->nworkers < nr_cpu_ids || due <= now)
			return q;
		if (due < *when)
			*when = due;
	}
	return NULL;
}

/*
 * Called and returns with the lock held.  "making" keeps the queue from being
 * destroyed in between.
 */
static int
manager_serve(struct workqueue_struct *q)
{
	struct worker *retired = q->retired;
	int error = 0;

	q->retired = NULL;
	q->making++;
	spin_unlock(&wkq_lock);
	if (retired != NULL)
		workers_join(retired);
	else
		error = worker_add(q, false);
	spin_lock(&wkq_lock);
	q->making--;
	os_cv_broadcast(&q->done);
	return error;
}

static void
manager_main(void *arg)
{
	struct workqueue_struct *q;
	uint64_t now, when;

	(void)arg;
	spin_lock(&wkq_lock);
	while (!service_ending) {
		when = NEVER;
		now = os_uptime();
		q = queue_in_need(now, &when);
		if (q != NULL && manager_serve(q) == 0)
			continue;
		if (q != NULL)
			when = now + RETRY_NSEC;
		if (when == NEVER)
			os_cv_wait(&manager_cv, &wkq_lock.os);
		else
			(void)os_cv_timedwait(&manager_cv, &wkq_lock.os,
			    when - now);
	}
	spin_unlock(&wkq_lock);
}

/*
 * The timer.
 */

static void
timer_main(void *arg)
{
	struct delayed_work *d;
	uint64_t now;

	(void)arg;
	spin_lock(&wkq_lock);
	while (!service_ending) {
		d = delayed;
		now = os_uptime();
		if (d == NULL)
			os_cv_wait(&timer_cv, &wkq_lock.os);
		else if (d->when > now)
			(void)os_cv_timedwait(&timer_cv, &wkq_lock.os,
			    d->when - now);
		else {
			delayed_unlink(d);
			enqueue(d->work.wq, &d->work);
		}
	}
	spin_unlock(&wkq_lock);
}

static void
service_end(void)
{

	spin_lock(&wkq_lock);
	service_ending = true;
	os_cv_broadcast(&manager_cv);
	os_cv_broadcast(&timer_cv);
	spin_unlock(&wkq_lock);
}

static int
service_begin(void)
{
	int error;

	os_cv_init(&manager_cv, "xfswkqmg");
	os_cv_init(&timer_cv, "xfswkqtm");
	service_ending = false;
	error = os_thread_create(&manager_thread, manager_main, NULL,
	    "xfswkqmanager");
	if (error != 0)
		return error;
	error = os_thread_create(&timer_thread, timer_main, NULL,
	    "xfswkqtimer");
	if (error != 0) {
		service_end();
		os_thread_join(&manager_thread);
	}
	return error;
}

static int
service_hold(void)
{
	int error = 0;

	mutex_lock(&service_mutex);
	if (service_users == 0)
		error = service_begin();
	if (error == 0)
		service_users++;
	mutex_unlock(&service_mutex);
	return error;
}

static void
service_release(void)
{

	mutex_lock(&service_mutex);
	if (--service_users == 0) {
		service_end();
		os_thread_join(&manager_thread);
		os_thread_join(&timer_thread);
		os_cv_destroy(&manager_cv);
		os_cv_destroy(&timer_cv);
	}
	mutex_unlock(&service_mutex);
}

/*
 * Queues.
 */

static unsigned int
worker_limit(unsigned int flags, int max_active)
{
	unsigned int n;

	if (max_active <= 0 || max_active > DEFAULT_WORKERS)
		return DEFAULT_WORKERS;
	n = max_active;
	if (flags & WQ_PERCPU)
		n *= nr_cpu_ids;
	return n < DEFAULT_WORKERS ? n : DEFAULT_WORKERS;
}

struct workqueue_struct *
alloc_workqueue(const char *fmt, unsigned int flags, int max_active, ...)
{
	struct workqueue_struct *q;
	unsigned int i;
	va_list ap;

	q = kzalloc_obj(*q, GFP_KERNEL);
	if (q == NULL)
		return NULL;
	va_start(ap, max_active);
	(void)vsnprintf(q->name, sizeof(q->name), fmt, ap);
	va_end(ap);
	os_cv_init(&q->more, "xfswkq");
	os_cv_init(&q->done, "xfsflush");
	q->limit = worker_limit(flags, max_active);
	if (service_hold() != 0) {
		kfree(q);
		return NULL;
	}
	spin_lock(&wkq_lock);
	q->next = queues;
	queues = q;
	spin_unlock(&wkq_lock);
	for (i = 0; i < LASTING_WORKERS && i < q->limit; i++) {
		if (worker_add(q, true) != 0) {
			destroy_workqueue(q);
			return NULL;
		}
	}
	return q;
}

static void
queue_check_delayed(const struct workqueue_struct *q)
{
	const struct delayed_work *d;

	for (d = delayed; d != NULL; d = d->next)
		if (d->work.wq == q)
			os_panic("%s destroyed with a delayed work", q->name);
}

static void
queues_unlink(struct workqueue_struct *q)
{
	struct workqueue_struct **qp;

	for (qp = &queues; *qp != q; qp = &(*qp)->next)
		;
	*qp = q->next;
}

void
xport_wkq_destroy(struct workqueue_struct *q)
{
	struct worker *retired;

	xport_wkq_drain(q);
	spin_lock(&wkq_lock);
	queue_check_delayed(q);
	q->dying = true;
	os_cv_broadcast(&q->more);
	while (q->nworkers > 0 || q->making > 0)
		os_cv_wait(&q->done, &wkq_lock.os);
	queues_unlink(q);
	retired = q->retired;
	spin_unlock(&wkq_lock);

	workers_join(retired);
	service_release();
	os_cv_destroy(&q->more);
	os_cv_destroy(&q->done);
	kfree(q);
}

void
xport_wkq_flush(struct workqueue_struct *q)
{
	uint64_t seq;

	spin_lock(&wkq_lock);
	seq = q->next_seq;
	while (!done_before(q, seq))
		os_cv_wait(&q->done, &wkq_lock.os);
	spin_unlock(&wkq_lock);
}

void
xport_wkq_drain(struct workqueue_struct *q)
{

	spin_lock(&wkq_lock);
	while (!done_before(q, q->next_seq))
		os_cv_wait(&q->done, &wkq_lock.os);
	spin_unlock(&wkq_lock);
}

/*
 * Works.
 */

void
xport_work_init(struct work_struct *w, work_func_t func)
{

	memset(w, 0, sizeof(*w));
	w->func = func;
	w->state = WORK_IDLE;
}

void
xport_dwork_init(struct delayed_work *d, work_func_t func)
{

	memset(d, 0, sizeof(*d));
	xport_work_init(&d->work, func);
}

bool
xport_work_queue(struct workqueue_struct *q, struct work_struct *w)
{
	bool queued;

	spin_lock(&wkq_lock);
	queued = w->state == WORK_IDLE && w->cancelling == 0;
	if (queued)
		enqueue(q, w);
	spin_unlock(&wkq_lock);
	return queued;
}

bool
xport_dwork_queue(struct workqueue_struct *q, struct delayed_work *d,
    unsigned long ticks)
{
	bool queued;

	spin_lock(&wkq_lock);
	queued = d->work.state == WORK_IDLE && d->work.cancelling == 0;
	if (queued)
		enqueue_later(q, d, ticks);
	spin_unlock(&wkq_lock);
	return queued;
}

/*
 * One that has come as far as its queue stays there.  XFS makes a work start
 * at once and then flushes the queue; another thread that sets a new time in
 * between would move the work out of the flush's sight.
 */
bool
xport_dwork_mod(struct workqueue_struct *q, struct delayed_work *d,
    unsigned long ticks)
{
	bool was_queued;

	spin_lock(&wkq_lock);
	was_queued = d->work.state != WORK_IDLE;
	if (d->work.state != WORK_QUEUED && d->work.cancelling == 0) {
		(void)dequeue(&d->work);
		enqueue_later(q, d, ticks);
	}
	spin_unlock(&wkq_lock);
	return was_queued;
}

/*
 * Wait for the queueing with this number, but not for a later one: the
 * function may well queue the work again each time.
 */
static bool
work_flush_locked(struct work_struct *w)
{
	struct workqueue_struct *q = w->wq;
	const struct worker *k = work_runner(w);
	uint64_t seq;

	if (w->state == WORK_QUEUED)
		seq = w->seq;
	else if (k != NULL)
		seq = k->seq;
	else
		return false;
	while ((w->state == WORK_QUEUED && w->seq <= seq) ||
	    ((k = work_runner(w)) != NULL && k->seq <= seq))
		os_cv_wait(&q->done, &wkq_lock.os);
	return true;
}

bool
xport_work_flush(struct work_struct *w)
{
	bool waited;

	spin_lock(&wkq_lock);
	waited = work_flush_locked(w);
	spin_unlock(&wkq_lock);
	return waited;
}

bool
xport_dwork_flush(struct delayed_work *d)
{
	bool waited;

	spin_lock(&wkq_lock);
	if (d->work.state == WORK_DELAYED) {
		(void)dequeue(&d->work);
		enqueue(d->work.wq, &d->work);
	}
	waited = work_flush_locked(&d->work);
	spin_unlock(&wkq_lock);
	return waited;
}

bool
xport_work_cancel(struct work_struct *w)
{
	bool was_queued;

	spin_lock(&wkq_lock);
	was_queued = dequeue(w);
	w->cancelling++;
	while (work_runner(w) != NULL)
		os_cv_wait(&w->wq->done, &wkq_lock.os);
	w->cancelling--;
	spin_unlock(&wkq_lock);
	return was_queued;
}

bool
xport_dwork_cancel(struct delayed_work *d)
{

	return xport_work_cancel(&d->work);
}
