/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Shared by the files in os/netbsd, and seen by nobody else.
 */

#ifndef _OS_NETBSD_NB_IMPL_H_
#define _OS_NETBSD_NB_IMPL_H_

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/condvar.h>
#include <sys/kernel.h>
#include <sys/lwp.h>
#include <sys/mutex.h>
#include <sys/proc.h>

#include "../../port/os.h"
#include "../../port/os_block.h"

CTASSERT(sizeof(kmutex_t) <= sizeof(os_mutex_t));
CTASSERT(sizeof(kmutex_t) <= sizeof(os_spin_t));
CTASSERT(sizeof(kcondvar_t) <= sizeof(os_cv_t));

/*
 * A thread that reads under os_rcu_enter has preemption disabled, which
 * ASSERT_SLEEPABLE does not look at.  If it slept, os_rcu_synchronize would
 * not wait for it.
 */
#define NB_ASSERT_SLEEPABLE() do {					\
	ASSERT_SLEEPABLE();						\
	KASSERTMSG(!kpreempt_disabled(), "sleeping in an RCU reader");	\
} while (0)

/* Nanoseconds to ticks: at least one, since zero means for ever. */
int	 nb_ticks(uint64_t nsec);

int	 nb_mem_init(void);
void	 nb_mem_fini(void);
void	 nb_mem_trim(void);

int	 nb_thread_init(void);
void	 nb_thread_fini(void);

int	 nb_rcu_init(void);
void	 nb_rcu_fini(void);

void	 nb_reclaim_init(void);
void	 nb_reclaim_fini(void);
int	 nb_reclaim_start(void);
void	 nb_reclaim_stop(void);
void	 nb_reclaim_kick(void);
bool	 nb_reclaim_self(void);

/* All of the above, in order.  Undoes what it did if it fails. */
int	 nb_os_init(void);
void	 nb_os_fini(void);

/*
 * The vnode is an open block device, and stays the caller's.  Every request
 * must have been answered before the detach.
 */
int	 nb_bdev_attach(struct vnode *vp, bool readonly, struct os_bdev **bp);
void	 nb_bdev_detach(struct os_bdev *b);

/* The same with a path, for the self-test and for external logs. */
int	 nb_bdev_open(const char *path, bool readonly, struct os_bdev **bp);
void	 nb_bdev_close(struct os_bdev *b);

#ifdef XPORT_SELFTEST
int	 nb_selftest(const char *device);
#endif

#endif /* _OS_NETBSD_NB_IMPL_H_ */
