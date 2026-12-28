/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_WORKQUEUE_H_
#define _PORT_LINUX_WORKQUEUE_H_

#include "os.h"
#include <linux/types.h>
#include <linux/compiler.h>

/*
 * Functions to be run later, in a thread.
 *
 * A work is queued at most once.  It is off the queue by the time its
 * function runs, so the function may queue it again or free it.  One work
 * never runs in two threads at once.
 */
struct workqueue_struct;
struct work_struct;

typedef void (*work_func_t)(struct work_struct *);

struct work_struct {
	work_func_t		 func;
	struct workqueue_struct	*wq;		/* where it was queued last */
	struct work_struct	*next;
	struct work_struct	*prev;
	uint64_t		 seq;
	unsigned int		 state;
	unsigned int		 cancelling;
};

struct delayed_work {
	struct work_struct	 work;
	struct delayed_work	*next;
	struct delayed_work	*prev;
	uint64_t		 when;		/* os_uptime */
};

/*
 * A queue with WQ_MEM_RECLAIM goes on when there is no memory: enough of its
 * threads for that are made with it.  The rest of the flags only advise
 * Linux.  max_active is how many works run at the same time, on one CPU for a
 * WQ_PERCPU queue and altogether for others; 0 leaves it open.
 */
#define WQ_UNBOUND		0x01
#define WQ_FREEZABLE		0x02
#define WQ_MEM_RECLAIM		0x04
#define WQ_HIGHPRI		0x08
#define WQ_SYSFS		0x10
#define WQ_PERCPU		0x20

#define alloc_workqueue		xport_alloc_workqueue
struct workqueue_struct *alloc_workqueue(const char *, unsigned int, int, ...)
	    __printf(1, 4);

#define INIT_WORK(w, fn)		xport_work_init(w, fn)
#define INIT_WORK_ONSTACK(w, fn)	xport_work_init(w, fn)
#define destroy_work_on_stack(w)	((void)(w))
#define INIT_DELAYED_WORK(d, fn)	xport_dwork_init(d, fn)

#define destroy_workqueue(q)		xport_wkq_destroy(q)
#define flush_workqueue(q)		xport_wkq_flush(q)
#define drain_workqueue(q)		xport_wkq_drain(q)
#define queue_work(q, w)		xport_work_queue(q, w)
#define flush_work(w)			xport_work_flush(w)
#define cancel_work_sync(w)		xport_work_cancel(w)
#define queue_delayed_work(q, d, t)	xport_dwork_queue(q, d, t)
#define mod_delayed_work(q, d, t)	xport_dwork_mod(q, d, t)
#define mod_delayed_work_on(c, q, d, t)	((void)(c), xport_dwork_mod(q, d, t))
#define flush_delayed_work(d)		xport_dwork_flush(d)
#define cancel_delayed_work_sync(d)	xport_dwork_cancel(d)

void	 xport_work_init(struct work_struct *, work_func_t);
void	 xport_dwork_init(struct delayed_work *, work_func_t);

/* Wait for what was queued before the call. */
void	 xport_wkq_flush(struct workqueue_struct *);
/* Wait until nothing is left, even if works queue more of them. */
void	 xport_wkq_drain(struct workqueue_struct *);
void	 xport_wkq_destroy(struct workqueue_struct *);

/* These may be called in completion context.  False: it was queued already. */
bool	 xport_work_queue(struct workqueue_struct *, struct work_struct *);
bool	 xport_dwork_queue(struct workqueue_struct *, struct delayed_work *,
	    unsigned long);
/*
 * Also sets a new time if the old one has not come yet.  True if it was queued
 * already.
 */
bool	 xport_dwork_mod(struct workqueue_struct *, struct delayed_work *,
	    unsigned long);

/* True if there was something to wait for. */
bool	 xport_work_flush(struct work_struct *);
bool	 xport_dwork_flush(struct delayed_work *);

/*
 * Afterwards the work is neither queued nor running, even if its function
 * would have queued it again.  True if it was queued.
 */
bool	 xport_work_cancel(struct work_struct *);
bool	 xport_dwork_cancel(struct delayed_work *);

static inline struct delayed_work *
to_delayed_work(struct work_struct *w)
{
	return (struct delayed_work *)(void *)
	    ((char *)w - offsetof(struct delayed_work, work));
}

#endif /* _PORT_LINUX_WORKQUEUE_H_ */
