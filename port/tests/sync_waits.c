/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <signal.h>

#include "sync_test.h"
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/freezer.h>
#include <linux/kthread.h>
#include <linux/ktime.h>
#include <linux/err.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/wait.h>

#define LOOPS	5000

/*
 * As xlog_grant_head_wait does it: the state is set under a lock, and the
 * waker finds the task in a list under that lock.  Two threads hand a turn
 * back and forth; a lost wakeup would stop both for ever.
 */
static spinlock_t turn_lock;
static unsigned int turn;
static struct task_struct *turn_waiter;

static void
turn_thread(unsigned int me)
{
	unsigned int i;

	for (i = 0; i < LOOPS; i++) {
		spin_lock(&turn_lock);
		while (turn != me) {
			turn_waiter = current;
			__set_current_state(TASK_UNINTERRUPTIBLE);
			spin_unlock(&turn_lock);
			schedule();
			spin_lock(&turn_lock);
		}
		turn = !me;
		if (turn_waiter != NULL)
			(void)wake_up_process(turn_waiter);
		turn_waiter = NULL;
		spin_unlock(&turn_lock);
	}
}

/*
 * As xfs_buf_wait_unpin does it: no lock at all between the waiter's look and
 * the waker's change.
 */
static wait_queue_head_t pin_queue;
static atomic_t pins, pin_round;

static void
unpin_thread(unsigned int n)
{
	DECLARE_WAITQUEUE(wait, current);
	unsigned int i;

	for (i = 0; i < LOOPS; i++) {
		if (n == 0) {
			while (atomic_read(&pin_round) != (int)i)
				cond_resched();
			if (atomic_dec_and_test(&pins))
				wake_up_all(&pin_queue);
			continue;
		}
		add_wait_queue(&pin_queue, &wait);
		for (;;) {
			set_current_state(TASK_UNINTERRUPTIBLE);
			if (atomic_read(&pins) == 0)
				break;
			io_schedule();
		}
		remove_wait_queue(&pin_queue, &wait);
		set_current_state(TASK_RUNNING);
		atomic_set(&pins, 1);
		atomic_inc(&pin_round);
	}
}

/*
 * Wakers that only wake if somebody seems to wait, with a barrier.
 */
static wait_queue_head_t lazy_queue;
static atomic_t lazy_ready, lazy_taken;

static void
lazy_thread(unsigned int n)
{
	unsigned int i;

	for (i = 0; i < LOOPS; i++) {
		if (n % 2 == 0) {
			atomic_inc(&lazy_ready);
			smp_mb__after_atomic();
			if (waitqueue_active(&lazy_queue))
				wake_up_all(&lazy_queue);
			continue;
		}
		wait_event(lazy_queue,
		    atomic_add_unless(&lazy_ready, -1, 0));
		atomic_inc(&lazy_taken);
	}
}

/*
 * As xlog_wait: exclusive waiters, and each wake_up lets one go.
 */
static wait_queue_head_t one_queue;
static spinlock_t one_lock;
static unsigned int one_waiting, one_gone;

static void
one_thread(unsigned int n)
{
	DECLARE_WAITQUEUE(wait, current);

	(void)n;
	spin_lock(&one_lock);
	one_waiting++;
	add_wait_queue_exclusive(&one_queue, &wait);
	__set_current_state(TASK_UNINTERRUPTIBLE);
	spin_unlock(&one_lock);
	schedule();
	remove_wait_queue(&one_queue, &wait);
	spin_lock(&one_lock);
	one_gone++;
	spin_unlock(&one_lock);
}

static void
one_waker(void *arg)
{
	unsigned int gone, want;

	(void)arg;
	for (;;) {
		spin_lock(&one_lock);
		gone = one_waiting;
		spin_unlock(&one_lock);
		if (gone == NTHREADS)
			break;
		cond_resched();
	}
	for (want = 1; want <= NTHREADS; want++) {
		wake_up(&one_queue);
		do {
			msleep(1);
			spin_lock(&one_lock);
			gone = one_gone;
			spin_unlock(&one_lock);
			CHECK(gone <= want);
		} while (gone != want);
	}
}

static unsigned long var;
static unsigned int var_bits;

static void
var_thread(unsigned int n)
{

	if (n == 0) {
		msleep(5);
		WRITE_ONCE(var, 1);
		wake_up_var(&var);
		msleep(5);
		smp_store_release(&var_bits, 0);
		wake_up_bit(&var_bits, 3);
	} else {
		DEFINE_WAIT_BIT(wait, &var_bits, 3);
		wait_queue_head_t *q = bit_waitqueue(&var_bits, 3);

		wait_var_event(&var, READ_ONCE(var) == 1);
		do {
			prepare_to_wait(q, &wait.wq_entry,
			    TASK_UNINTERRUPTIBLE);
			if (smp_load_acquire(&var_bits) != 0)
				io_schedule();
		} while (smp_load_acquire(&var_bits) != 0);
		finish_wait(q, &wait.wq_entry);
	}
}

static void
time_check(void)
{
	wait_queue_head_t q;
	uint64_t start = os_uptime();
	unsigned long before = jiffies;
	ktime_t when;

	init_waitqueue_head(&q);
	CHECK(wait_event_timeout(q, false, msecs_to_jiffies(30)) == 0);
	CHECK(os_uptime() - start >= 29000000);
	CHECK(wait_event_timeout(q, true, 5) == 5);
	CHECK(wait_event_timeout(q, true, 0) == 1);
	CHECK(schedule_timeout_uninterruptible(10) == 0);
	CHECK(time_after(jiffies, before));
	CHECK(!time_after(before, jiffies));
	CHECK(time_after(5UL, ~0UL - 5));

	when = ktime_add_ns(ktime_get(), 20000000);
	set_current_state(TASK_KILLABLE);
	CHECK(schedule_hrtimeout(&when, HRTIMER_MODE_ABS) == 0);
	CHECK(ktime_get() >= when);
	/* Not asleep, so this returns at once. */
	schedule();
	CHECK(get_current_state() == TASK_RUNNING);
	CHECK(msecs_to_jiffies(0) == 0 && msecs_to_jiffies(1) > 0);
}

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
test_waits(void)
{
	os_thread_t t;

	spin_lock_init(&turn_lock);
	run_threads(2, turn_thread);

	init_waitqueue_head(&pin_queue);
	atomic_set(&pins, 1);
	atomic_set(&pin_round, 0);
	run_threads(2, unpin_thread);

	init_waitqueue_head(&lazy_queue);
	atomic_set(&lazy_ready, 0);
	atomic_set(&lazy_taken, 0);
	run_threads(NTHREADS, lazy_thread);
	CHECK(atomic_read(&lazy_taken) == NTHREADS / 2 * LOOPS);

	init_waitqueue_head(&one_queue);
	spin_lock_init(&one_lock);
	one_waiting = one_gone = 0;
	CHECK(os_thread_create(&t, one_waker, NULL, "waker") == 0);
	run_threads(NTHREADS, one_thread);
	os_thread_join(&t);
	CHECK(!waitqueue_active(&one_queue));

	var = 0;
	var_bits = 8;
	run_threads(4, var_thread);
	time_check();
	run_threads(1, signal_thread);
}

/*
 * As xfsaild: sleeps when idle, works when woken, and goes when told.
 */
static spinlock_t daemon_lock;
static unsigned int daemon_todo, daemon_did;

static int
daemon_main(void *arg)
{
	unsigned int flag = memalloc_noreclaim_save();
	bool idle;

	CHECK(arg == &daemon_todo);
	set_freezable();
	for (;;) {
		set_current_state(TASK_INTERRUPTIBLE | TASK_FREEZABLE);
		if (kthread_should_stop()) {
			__set_current_state(TASK_RUNNING);
			break;
		}
		spin_lock(&daemon_lock);
		idle = daemon_todo == 0;
		daemon_did += daemon_todo;
		daemon_todo = 0;
		spin_unlock(&daemon_lock);
		if (idle) {
			schedule();
			continue;
		}
		__set_current_state(TASK_RUNNING);
		try_to_freeze();
	}
	memalloc_noreclaim_restore(flag);
	return 17;
}

static struct task_struct *daemon_task;

static void
daemon_feeder(unsigned int n)
{
	unsigned int i;

	(void)n;
	for (i = 0; i < LOOPS; i++) {
		spin_lock(&daemon_lock);
		if (daemon_todo++ == 0)
			(void)wake_up_process(daemon_task);
		spin_unlock(&daemon_lock);
	}
}

static unsigned int
daemon_done(void)
{
	unsigned int n;

	spin_lock(&daemon_lock);
	n = daemon_did;
	spin_unlock(&daemon_lock);
	return n;
}

static atomic_t park_beats;

static int
park_main(void *arg)
{

	(void)arg;
	while (!kthread_should_stop()) {
		if (kthread_should_park())
			kthread_parkme();
		atomic_inc(&park_beats);
		cond_resched();
	}
	return atomic_read(&park_beats) != 0;
}

static void
park_check(void)
{
	struct task_struct *t;
	unsigned int i;
	int beats;

	atomic_set(&park_beats, 0);
	t = kthread_create(park_main, NULL, "park/%d", 1);
	CHECK(!IS_ERR(t));
	CHECK(kthread_park(t) == 0);
	CHECK(atomic_read(&park_beats) == 0);
	for (i = 0; i < 200; i++) {
		kthread_unpark(t);
		if (i % 3 == 0)
			while (atomic_read(&park_beats) == 0)
				cond_resched();
		CHECK(kthread_park(t) == 0);
		beats = atomic_read(&park_beats);
		cond_resched();
		CHECK(beats == atomic_read(&park_beats));
	}
	CHECK(kthread_park(t) == -EBUSY);
	CHECK(kthread_stop(t) == 1);
}

void
test_kthreads(void)
{
	struct task_struct *t;

	spin_lock_init(&daemon_lock);
	daemon_todo = daemon_did = 0;
	daemon_task = kthread_run(daemon_main, &daemon_todo, "daemon/%s", "x");
	CHECK(!IS_ERR(daemon_task));
	CHECK(strcmp(daemon_task->comm, "daemon/x") == 0);
	run_threads(NTHREADS, daemon_feeder);
	while (daemon_done() != NTHREADS * LOOPS)
		msleep(1);
	CHECK(kthread_stop(daemon_task) == 17);

	/* Told to stop before it ever ran. */
	t = kthread_create(daemon_main, NULL, "never");
	CHECK(!IS_ERR(t));
	CHECK(kthread_stop(t) == -EINTR);
	park_check();
}
