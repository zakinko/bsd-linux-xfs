/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Apart from sync_waits.c, which so runs where there are no signals to send.
 */

#include <signal.h>

#include "sync_test.h"
#include <linux/ktime.h>
#include <linux/sched.h>
#include <linux/wait.h>

/*
 * A signal that ends the process ends both kinds of sleep, another only the
 * interruptible one.
 */
static void
signal_thread(unsigned int n)
{
	wait_queue_head_t q;
	sigset_t set, old;
	int got;

	(void)n;
	init_waitqueue_head(&q);
	(void)sigfillset(&set);
	(void)pthread_sigmask(SIG_BLOCK, &set, &old);
	(void)pthread_kill(pthread_self(), SIGUSR1);
	CHECK(wait_event_interruptible(q, false) == -EINTR);
	CHECK(wait_event_interruptible(q, true) == 0);
	set_current_state(TASK_KILLABLE);
	CHECK(schedule_timeout(msecs_to_jiffies(20)) == 0);
	CHECK(!fatal_signal_pending(current));
	(void)pthread_kill(pthread_self(), SIGTERM);
	CHECK(fatal_signal_pending(current));
	CHECK(wait_event_killable(q, false) == -EINTR);
	(void)sigwait(&set, &got);
	(void)sigwait(&set, &got);
	(void)pthread_sigmask(SIG_SETMASK, &old, NULL);
}

void
test_signals(void)
{

	run_threads(1, signal_thread);
}
