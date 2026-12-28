/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_WAIT_H_
#define _PORT_LINUX_WAIT_H_

#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/errno.h>

/*
 * Queues of threads that wait for something to change.  wake_up wakes all
 * those that are not exclusive and one that is; wake_up_all wakes them all.
 * Both may be called in completion context.
 */
struct wait_queue_entry {
	struct task_struct	*task;
	struct wait_queue_entry	*next;
	struct wait_queue_entry	*prev;
	bool			 queued;
	bool			 exclusive;
	bool			 autoremove;	/* waking takes it off */
};

typedef struct wait_queue_head {
	spinlock_t		 lock;
	struct wait_queue_entry	*first;
	struct wait_queue_entry	*last;
} wait_queue_head_t;

#define DECLARE_WAITQUEUE(name, tsk)					\
	struct wait_queue_entry name = { .task = (tsk) }
#define DEFINE_WAIT(name)						\
	struct wait_queue_entry name = { .task = current, .autoremove = true }

#define init_waitqueue_head(q)		xport_wq_init(q)
#define add_wait_queue(q, e)		xport_wq_add(q, e, false)
#define add_wait_queue_exclusive(q, e)	xport_wq_add(q, e, true)
#define remove_wait_queue(q, e)		xport_wq_remove(q, e)
#define prepare_to_wait(q, e, s)	xport_wq_prepare(q, e, s)
#define finish_wait(q, e)		xport_wq_finish(q, e)
#define wake_up(q)			xport_wq_wake(q, 1)
#define wake_up_all(q)			xport_wq_wake(q, 0)

void	 xport_wq_init(struct wait_queue_head *);
void	 xport_wq_add(struct wait_queue_head *, struct wait_queue_entry *,
	    bool);
void	 xport_wq_remove(struct wait_queue_head *, struct wait_queue_entry *);
void	 xport_wq_prepare(struct wait_queue_head *, struct wait_queue_entry *,
	    unsigned int);
void	 xport_wq_finish(struct wait_queue_head *, struct wait_queue_entry *);
void	 xport_wq_wake(struct wait_queue_head *, unsigned int);

/*
 * Without the lock: whoever changed the thing waited for needs a full
 * barrier between that and this.
 */
static inline bool
waitqueue_active(struct wait_queue_head *q)
{
	return READ_ONCE(q->first) != NULL;
}

/*
 * Wait until cond is true, or "stop" is.  Leaves cond's value in "res".
 */
#define xport_wait_event(q, cond, res, state, stop, sleep)	do {	\
	DEFINE_WAIT(__we);						\
									\
	for (;;) {							\
		prepare_to_wait(q, &__we, state);			\
		(res) = !!(cond);					\
		if ((res) || (stop))					\
			break;						\
		sleep;							\
	}								\
	finish_wait(q, &__we);						\
} while (0)

#define wait_event(q, cond)	do {					\
	bool __ok = !!(cond);						\
									\
	if (!__ok)							\
		xport_wait_event(&(q), cond, __ok, TASK_UNINTERRUPTIBLE,\
		    false, schedule());					\
} while (0)

/* 0 if cond is still false after so many ticks, or else more. */
#define wait_event_timeout(q, cond, ticks)	__extension__ ({	\
	long __left = (ticks);						\
	bool __ok = !!(cond);						\
									\
	if (!__ok)							\
		xport_wait_event(&(q), cond, __ok, TASK_UNINTERRUPTIBLE,\
		    __left == 0, __left = schedule_timeout(__left));	\
	__ok ? (__left > 0 ? __left : 1) : 0;				\
})

/*
 * Linux returns -ERESTARTSYS here, for the way out of the system call to turn
 * into EINTR or a restart.  That way out is not ours, so say EINTR.
 */
#define xport_wait_event_sig(q, cond, state, sig)	__extension__ ({\
	bool __ok = !!(cond);						\
									\
	if (!__ok)							\
		xport_wait_event(&(q), cond, __ok, state, sig,		\
		    schedule());					\
	__ok ? 0 : -EINTR;						\
})
#define wait_event_interruptible(q, cond)				\
	xport_wait_event_sig(q, cond, TASK_INTERRUPTIBLE,		\
	    signal_pending(current))
#define wait_event_killable(q, cond)					\
	xport_wait_event_sig(q, cond, TASK_KILLABLE,			\
	    fatal_signal_pending(current))

/*
 * Waiting for a variable or a bit of one, on a queue shared with whatever
 * else has the same hash.
 */
struct wait_queue_head *xport_wait_table(const void *, unsigned int);

struct wait_bit_queue_entry {
	struct wait_queue_entry	wq_entry;
};

#define DEFINE_WAIT_BIT(name, word, bit)				\
	struct wait_bit_queue_entry name = {				\
		.wq_entry = { .task = current, .autoremove = true }	\
	}
#define bit_waitqueue(word, bit)	xport_wait_table(word, bit)
#define wake_up_bit(word, bit)		wake_up_all(xport_wait_table(word, bit))

#define XPORT_NOT_A_BIT			(~0U)
#define wake_up_var(var)	\
	wake_up_all(xport_wait_table(var, XPORT_NOT_A_BIT))
#define wait_var_event(var, cond)					\
	wait_event(*xport_wait_table(var, XPORT_NOT_A_BIT), cond)

#endif /* _PORT_LINUX_WAIT_H_ */
