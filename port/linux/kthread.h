/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_KTHREAD_H_
#define _PORT_LINUX_KTHREAD_H_

#include <linux/sched.h>

/*
 * Threads.  kthread_create makes one that does not start before the first
 * wake_up_process.  kthread_stop asks it to return, waits until it has, and
 * gives what it returned; the task is gone after that.  A parked thread stays
 * in kthread_parkme until kthread_unpark.
 */
#define kthread_create		xport_kthread_create
#define kthread_stop		xport_kthread_stop
#define kthread_should_stop	xport_kthread_should_stop
#define kthread_park		xport_kthread_park
#define kthread_unpark		xport_kthread_unpark
#define kthread_parkme		xport_kthread_parkme
#define kthread_should_park	xport_kthread_should_park

struct task_struct *kthread_create(int (*)(void *), void *, const char *, ...)
	    __printf(3, 4);
int	 kthread_stop(struct task_struct *);
bool	 kthread_should_stop(void);
int	 kthread_park(struct task_struct *);
void	 kthread_unpark(struct task_struct *);
void	 kthread_parkme(void);
bool	 kthread_should_park(void);

/* The value may be an ERR_PTR, which is what a small negative number is. */
#define kthread_run(fn, arg, ...)	__extension__ ({		\
	struct task_struct *__kt = kthread_create(fn, arg, __VA_ARGS__);\
	if ((uintptr_t)__kt < (uintptr_t)-4095)				\
		wake_up_process(__kt);					\
	__kt;								\
})

#endif /* _PORT_LINUX_KTHREAD_H_ */
