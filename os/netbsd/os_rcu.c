/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Readers that take no lock.
 *
 * A reader disables preemption.  A low priority cross call runs in a thread
 * bound to each CPU, so when it has run on all of them, every reader that
 * was inside when it was made has left.  This holds for readers in soft
 * interrupts too, since a thread does not run before those are done.
 *
 * pserialize(9) gives readers the same thing at a raised spl, and lets only
 * one thread at a time wait, under a lock of the caller's.  It buys nothing
 * here.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/xcall.h>

static struct {
	kmutex_t	  lock;
	kcondvar_t	  work;		/* the thread waits here */
	kcondvar_t	  idle;		/* os_rcu_barrier waits here */
	struct os_rcu	 *head;
	struct os_rcu	**tail;
	uint64_t	  queued;	/* calls ever made */
	uint64_t	  done;		/* of those, how many have run */
	unsigned int	  waiters;
	bool		  dying;
	os_thread_t	  thread;
} nb_rcu;

void
os_rcu_enter(void)
{

	kpreempt_disable();
	__insn_barrier();
}

void
os_rcu_exit(void)
{

	__insn_barrier();
	kpreempt_enable();
}

void
os_rcu_synchronize(void)
{

	NB_ASSERT_SLEEPABLE();
	xc_barrier(0);
}

void
os_rcu_call(struct os_rcu *r, void (*fn)(struct os_rcu *))
{

	r->next = NULL;
	r->fn = fn;

	mutex_spin_enter(&nb_rcu.lock);
	*nb_rcu.tail = r;
	nb_rcu.tail = &r->next;
	nb_rcu.queued++;
	cv_signal(&nb_rcu.work);
	mutex_spin_exit(&nb_rcu.lock);
}

void
os_rcu_barrier(void)
{
	uint64_t target;

	NB_ASSERT_SLEEPABLE();
	KASSERT(curlwp != nb_rcu.thread.nb_lwp);

	mutex_spin_enter(&nb_rcu.lock);
	target = nb_rcu.queued;
	nb_rcu.waiters++;
	cv_signal(&nb_rcu.work);
	while (nb_rcu.done < target)
		cv_wait(&nb_rcu.idle, &nb_rcu.lock);
	nb_rcu.waiters--;
	mutex_spin_exit(&nb_rcu.lock);
}

/* The callback may free r, so look at next first. */
static void
nb_rcu_run(struct os_rcu *r)
{
	struct os_rcu *next;

	for (; r != NULL; r = next) {
		next = r->next;
		(*r->fn)(r);
	}
}

static void
nb_rcu_thread(void *arg)
{
	struct os_rcu *batch;
	uint64_t end;

	mutex_spin_enter(&nb_rcu.lock);
	for (;;) {
		if (nb_rcu.head == NULL) {
			if (nb_rcu.dying)
				break;
			cv_wait(&nb_rcu.work, &nb_rcu.lock);
			continue;
		}
		/*
		 * Let a tick's worth of calls gather, so that a busy file
		 * system does not interrupt every CPU for each of them.
		 */
		if (nb_rcu.waiters == 0 && !nb_rcu.dying)
			(void)cv_timedwait(&nb_rcu.work, &nb_rcu.lock, 1);

		batch = nb_rcu.head;
		end = nb_rcu.queued;
		nb_rcu.head = NULL;
		nb_rcu.tail = &nb_rcu.head;
		mutex_spin_exit(&nb_rcu.lock);

		xc_barrier(0);
		nb_rcu_run(batch);

		mutex_spin_enter(&nb_rcu.lock);
		nb_rcu.done = end;
		cv_broadcast(&nb_rcu.idle);
	}
	mutex_spin_exit(&nb_rcu.lock);
}

int
nb_rcu_init(void)
{
	int error;

	memset(&nb_rcu, 0, sizeof(nb_rcu));
	mutex_init(&nb_rcu.lock, MUTEX_DEFAULT, IPL_VM);
	cv_init(&nb_rcu.work, "xfsrcu");
	cv_init(&nb_rcu.idle, "xfsrcub");
	nb_rcu.tail = &nb_rcu.head;

	error = os_thread_create(&nb_rcu.thread, nb_rcu_thread, NULL, "xfsrcu");
	if (error == 0)
		return 0;

	cv_destroy(&nb_rcu.idle);
	cv_destroy(&nb_rcu.work);
	mutex_destroy(&nb_rcu.lock);
	return error;
}

void
nb_rcu_fini(void)
{

	mutex_spin_enter(&nb_rcu.lock);
	nb_rcu.dying = true;
	cv_signal(&nb_rcu.work);
	mutex_spin_exit(&nb_rcu.lock);
	os_thread_join(&nb_rcu.thread);

	KASSERT(nb_rcu.done == nb_rcu.queued);
	cv_destroy(&nb_rcu.idle);
	cv_destroy(&nb_rcu.work);
	mutex_destroy(&nb_rcu.lock);
}
