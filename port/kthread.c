/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Threads that XFS makes.
 */

#include "os.h"
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/slab.h>

struct xport_kthread {
	struct task_struct	 task;
	os_thread_t		 thread;
	int			(*fn)(void *);
	void			*arg;
	int			 ret;
	unsigned int		 should_stop;
	unsigned int		 should_park;	/* 0, or which time it is */
	unsigned int		 parkings;	/* these two are the parker's */
	bool			 is_parked;
	struct completion	 parked;
};

/*
 * The task belongs to whoever calls kthread_stop, so the thread must not
 * leave it behind for the system to free.
 */
static void
kthread_main(void *arg)
{
	struct xport_kthread *k = arg;
	struct os_tls *tls = os_thread_local();

	tls->wait = &k->task;
	/* kthread_create set the state to that of a sleeping thread. */
	schedule();
	k->ret = -EINTR;
	if (!kthread_should_stop()) {
		kthread_parkme();
		k->ret = k->fn(k->arg);
	}
	tls->wait = NULL;
}

struct task_struct *
kthread_create(int (*fn)(void *), void *arg, const char *fmt, ...)
{
	char name[TASK_COMM_LEN];
	struct xport_kthread *k;
	va_list ap;
	int error;

	k = kzalloc(sizeof(*k), GFP_KERNEL);
	if (k == NULL)
		return ERR_PTR(-ENOMEM);
	va_start(ap, fmt);
	(void)vsnprintf(name, sizeof(name), fmt, ap);
	va_end(ap);
	xport_task_init(&k->task, name);
	k->task.kthread = k;
	k->task.state = TASK_UNINTERRUPTIBLE;
	k->fn = fn;
	k->arg = arg;
	init_completion(&k->parked);
	error = os_thread_create(&k->thread, kthread_main, k, name);
	if (error != 0) {
		xport_task_fini(&k->task);
		kfree(k);
		return ERR_PTR(-error);
	}
	return &k->task;
}

int
kthread_stop(struct task_struct *t)
{
	struct xport_kthread *k = t->kthread;
	int ret;

	WRITE_ONCE(k->should_stop, 1);
	kthread_unpark(t);
	(void)wake_up_process(t);
	os_thread_join(&k->thread);
	ret = k->ret;
	xport_task_fini(t);
	kfree(k);
	return ret;
}

bool
kthread_should_stop(void)
{

	return READ_ONCE(current->kthread->should_stop) != 0;
}

bool
kthread_should_park(void)
{

	return READ_ONCE(current->kthread->should_park) != 0;
}

/*
 * Returns when the thread is parked, or is about to stop.
 */
int
kthread_park(struct task_struct *t)
{
	struct xport_kthread *k = t->kthread;

	if (k->is_parked)
		return -EBUSY;
	k->is_parked = true;
	if (++k->parkings == 0)
		k->parkings = 1;
	WRITE_ONCE(k->should_park, k->parkings);
	(void)wake_up_process(t);
	wait_for_completion(&k->parked);
	return 0;
}

void
kthread_unpark(struct task_struct *t)
{
	struct xport_kthread *k = t->kthread;

	if (!k->is_parked)
		return;
	k->is_parked = false;
	WRITE_ONCE(k->should_park, 0);
	(void)wake_up_process(t);
}

/*
 * The thread may be unparked and parked again before it gets to run, and the
 * second parker wants to be told too.
 */
void
kthread_parkme(void)
{
	struct xport_kthread *k = current->kthread;
	unsigned int parking, told = 0;

	for (;;) {
		set_current_state(TASK_UNINTERRUPTIBLE);
		parking = READ_ONCE(k->should_park);
		if (parking == 0)
			break;
		if (parking != told)
			complete(&k->parked);
		told = parking;
		schedule();
	}
	set_current_state(TASK_RUNNING);
}
