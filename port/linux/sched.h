/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SCHED_H_
#define _PORT_LINUX_SCHED_H_

#include "os.h"
#include <linux/types.h>
#include <linux/compiler.h>
#include <linux/spinlock.h>
#include <linux/jiffies.h>
#include <linux/smp.h>

/*
 * What XFS wants to know of a thread, and how it sleeps.
 *
 * A thread says that it is going to sleep, then looks once more at what it
 * waits for, then calls schedule.  A wake_up_process in between makes
 * schedule return at once.  It may also return for no reason.
 */
#define TASK_RUNNING		0x0000
#define TASK_INTERRUPTIBLE	0x0001	/* any signal wakes it */
#define TASK_UNINTERRUPTIBLE	0x0002
#define TASK_WAKEKILL		0x0100	/* a deadly signal wakes it */
#define TASK_KILLABLE		(TASK_WAKEKILL | TASK_UNINTERRUPTIBLE)
#define TASK_FREEZABLE		0	/* suspending is up to the system */

#define PF_MEMALLOC		0x0800	/* it is freeing up memory */
#define PF_MEMALLOC_NOFS	0x40000

#define TASK_COMM_LEN		16

struct xport_kthread;

struct task_struct {
	unsigned int		 flags;
	void			*journal_info;
	int			 pid;
	char			 comm[TASK_COMM_LEN];

	/* The rest is for port/. */
	spinlock_t		 lock;
	os_cv_t			 cv;
	unsigned int		 state;
	unsigned int		 cpu;		/* if cpu_depth > 0 */
	unsigned int		 cpu_depth;
	struct xport_kthread	*kthread;	/* NULL if not made here */
};

struct task_struct *xport_current(void);
struct task_struct *xport_current_or_null(void);
void	 xport_task_init(struct task_struct *, const char *);
void	 xport_task_fini(struct task_struct *);
void	 xport_set_state(unsigned int);
unsigned int xport_get_state(void);
void	 xport_schedule(void);
long	 xport_schedule_timeout(long);
int	 xport_schedule_until(uint64_t);	/* 0 if the time ran out */
int	 xport_wake_up_process(struct task_struct *);

#define current				xport_current()
#define set_current_state(s)		xport_set_state(s)
#define __set_current_state(s)		xport_set_state(s)
#define get_current_state()		xport_get_state()
#define schedule()			xport_schedule()
#define io_schedule()			xport_schedule()
#define schedule_timeout(t)		xport_schedule_timeout(t)
#define schedule_timeout_uninterruptible(t)				\
	(xport_set_state(TASK_UNINTERRUPTIBLE), xport_schedule_timeout(t))
#define wake_up_process(t)		xport_wake_up_process(t)
#define cond_resched()			os_yield()
#define might_sleep()			((void)0)

#define MAX_SCHEDULE_TIMEOUT		__LONG_MAX__

#endif /* _PORT_LINUX_SCHED_H_ */
