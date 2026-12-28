/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Threads as XFS sees them, and going to sleep.
 *
 * A thread's state is guarded by a lock of its own.  That is what keeps a
 * wakeup from getting lost: the thread sets the state and then looks at what
 * it waits for; the other side changes that and then calls wake_up_process.
 * If the waker has the lock first, the thread sees the change when it looks.
 * If the thread has it first, the waker finds the state set and resets it,
 * and schedule does not sleep.
 */

#include "os.h"
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/mm.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/timekeeping.h>

#define NSEC_PER_MSEC	1000000ULL
#define NEVER		UINT64_MAX

/*
 * How often to look for a signal when os.h has no way to wait for it.
 */
#define SIGNAL_NSEC	(100 * NSEC_PER_MSEC)

static int last_pid;

void
xport_task_init(struct task_struct *t, const char *name)
{

	memset(t, 0, sizeof(*t));
	spin_lock_init(&t->lock);
	os_cv_init(&t->cv, "xfstask");
	t->state = TASK_RUNNING;
	t->pid = __atomic_add_fetch(&last_pid, 1, __ATOMIC_RELAXED);
	(void)snprintf(t->comm, sizeof(t->comm), "%s", name);
}

void
xport_task_fini(struct task_struct *t)
{

	os_cv_destroy(&t->cv);
	os_spin_destroy(&t->lock.os);
}

/*
 * A thread that was not made here gets its task when it first needs it, which
 * may be with a spin lock held.
 */
static struct task_struct *
task_adopt(struct os_tls *tls)
{
	struct task_struct *t;

	t = os_alloc(sizeof(*t), OS_M_NOSLEEP);
	while (t == NULL)
		t = os_alloc(sizeof(*t), OS_M_NOFS);
	xport_task_init(t, "user");
	tls->wait = t;
	return t;
}

struct task_struct *
xport_current_or_null(void)
{

	return os_thread_local()->wait;
}

struct task_struct *
xport_current(void)
{
	struct os_tls *tls = os_thread_local();

	if (unlikely(tls->wait == NULL))
		return task_adopt(tls);
	return tls->wait;
}

void
xport_thread_exit(struct os_tls *tls)
{
	struct task_struct *t = tls->wait;

	tls->wait = NULL;
	if (t == NULL)
		return;
	xport_task_fini(t);
	os_free(t, sizeof(*t));
}

/*
 * The barrier is for those who look at waitqueue_active, without a lock.
 */
void
xport_set_state(unsigned int state)
{
	struct task_struct *t = current;

	spin_lock(&t->lock);
	t->state = state;
	spin_unlock(&t->lock);
	smp_mb();
}

unsigned int
xport_get_state(void)
{
	struct task_struct *t = current;
	unsigned int state;

	spin_lock(&t->lock);
	state = t->state;
	spin_unlock(&t->lock);
	return state;
}

int
xport_wake_up_process(struct task_struct *t)
{
	bool slept;

	spin_lock(&t->lock);
	slept = t->state != TASK_RUNNING;
	if (slept) {
		t->state = TASK_RUNNING;
		os_cv_signal(&t->cv);
	}
	spin_unlock(&t->lock);
	return slept;
}

bool
xport_signal_pending(void)
{

	return current->kthread == NULL && os_signal_pending();
}

bool
xport_fatal_signal_pending(void)
{

	return current->kthread == NULL && os_signal_fatal();
}

static bool
signal_ends_sleep(unsigned int state)
{

	if (state & TASK_INTERRUPTIBLE)
		return xport_signal_pending();
	if (state & TASK_WAKEKILL)
		return xport_fatal_signal_pending();
	return false;
}

/*
 * Sleep once.  The lock is held.  "nsec" is NEVER, or the time that is left.
 *
 * os_cv_wait_sig cannot be used in two cases: with a time limit, and when a
 * signal is pending that does not end this sleep, for it would not sleep at
 * all.  Then look again after a while.
 */
static void
task_wait(struct task_struct *t, uint64_t nsec, bool heeds_signals,
    bool signalled)
{

	if (!heeds_signals && nsec == NEVER)
		os_cv_wait(&t->cv, &t->lock.os);
	else if (heeds_signals && nsec == NEVER && !signalled)
		(void)os_cv_wait_sig(&t->cv, &t->lock.os);
	else if (heeds_signals && nsec > SIGNAL_NSEC)
		(void)os_cv_timedwait(&t->cv, &t->lock.os, SIGNAL_NSEC);
	else
		(void)os_cv_timedwait(&t->cv, &t->lock.os, nsec);
}

/*
 * Sleep until woken, or until the clock says "when".  Returns whether there
 * was time left.  The state is TASK_RUNNING afterwards.
 */
static bool
task_sleep(struct task_struct *t, uint64_t when)
{
	unsigned int state = xport_get_state();
	bool heeds_signals, signalled = false;
	bool in_time = true;
	uint64_t now;

	heeds_signals = t->kthread == NULL &&
	    (state & (TASK_INTERRUPTIBLE | TASK_WAKEKILL)) != 0;
	for (;;) {
		if (heeds_signals) {
			if (signal_ends_sleep(state)) {
				os_yield();
				break;
			}
			signalled = os_signal_pending();
		}
		now = when == NEVER ? 0 : os_uptime();
		if (now >= when) {
			in_time = false;
			break;
		}
		spin_lock(&t->lock);
		if (t->state != TASK_RUNNING)
			task_wait(t, when == NEVER ? NEVER : when - now,
			    heeds_signals, signalled);
		state = t->state;
		spin_unlock(&t->lock);
		if (state == TASK_RUNNING)
			return true;
	}
	xport_set_state(TASK_RUNNING);
	return in_time;
}

/*
 * A thread that does not mean to sleep lets others run.
 */
static bool
task_schedule(uint64_t when)
{

	if (xport_get_state() == TASK_RUNNING) {
		os_yield();
		return true;
	}
	return task_sleep(current, when);
}

void
xport_schedule(void)
{

	(void)task_schedule(NEVER);
}

int
xport_schedule_until(uint64_t when)
{

	return task_schedule(when);
}

static uint64_t
ticks_from_now(uint64_t now, unsigned long ticks)
{
	uint64_t nsec;

	if (__builtin_mul_overflow((uint64_t)ticks, XPORT_TICK_NSEC, &nsec) ||
	    __builtin_add_overflow(now, nsec, &nsec))
		return NEVER;
	return nsec;
}

/*
 * Returns how many ticks were left: 0 if and only if the time ran out.
 */
long
xport_schedule_timeout(long ticks)
{
	uint64_t now, when;

	if (ticks == MAX_SCHEDULE_TIMEOUT) {
		xport_schedule();
		return ticks;
	}
	when = ticks_from_now(os_uptime(), ticks > 0 ? ticks : 0);
	if (!task_schedule(when))
		return 0;
	now = os_uptime();
	if (now >= when)
		return 0;
	return (long)((when - now + XPORT_TICK_NSEC - 1) / XPORT_TICK_NSEC);
}

int
xport_schedule_hrtimeout(const ktime_t *t, enum hrtimer_mode mode)
{

	(void)mode;
	return xport_schedule_until(*t > 0 ? (uint64_t)*t : 0) ? -EINTR : 0;
}

void
xport_msleep(unsigned int ms)
{
	uint64_t when = os_uptime() + ms * NSEC_PER_MSEC;

	do {
		xport_set_state(TASK_UNINTERRUPTIBLE);
	} while (xport_schedule_until(when));
}

void
xport_mdelay(unsigned int ms)
{
	uint64_t when = os_uptime() + ms * NSEC_PER_MSEC;

	while (os_uptime() < when)
		barrier();
}

/*
 * Long enough for the system to find some memory.
 */
void
xport_memory_wait(void)
{

	xport_msleep(20);
}

/*
 * Never less than asked for, and never so long that it looks like the past.
 */
unsigned long
xport_msecs_to_jiffies(unsigned int ms)
{
	uint64_t ticks = ((uint64_t)ms * HZ + 999) / 1000;

	return ticks > MAX_JIFFY_OFFSET ? MAX_JIFFY_OFFSET :
	    (unsigned long)ticks;
}

time64_t
xport_real_seconds(void)
{
	int64_t sec;
	uint32_t nsec;

	os_realtime(&sec, &nsec);
	return sec;
}

void
xport_real_ts64(struct timespec64 *ts)
{
	int64_t sec;
	uint32_t nsec;

	os_realtime(&sec, &nsec);
	ts->tv_sec = sec;
	ts->tv_nsec = (long)nsec;
}
