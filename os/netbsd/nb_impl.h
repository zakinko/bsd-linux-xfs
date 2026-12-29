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
#include <sys/kauth.h>
#include <sys/kernel.h>
#include <sys/lwp.h>
#include <sys/mutex.h>
#include <sys/proc.h>

#include "../../port/os.h"
#include "../../port/os_block.h"
#include "../../port/os_vfs.h"

CTASSERT(sizeof(kcondvar_t) <= sizeof(os_cv_t));

/*
 * A thread that reads under os_rcu_enter has preemption disabled, which
 * ASSERT_SLEEPABLE does not look at.  If it slept, os_rcu_synchronize would
 * not wait for it.  kpreempt_disabled() may only be asked with preemption
 * disabled: it looks at the CPU, which may have become another one by then, in
 * the middle of an interrupt.
 */
#define NB_ASSERT_SLEEPABLE() do {					\
	ASSERT_SLEEPABLE();						\
	KASSERTMSG(curlwp->l_nopreempt == 0,				\
	    "sleeping in an RCU reader, %d", curlwp->l_nopreempt);	\
} while (0)

/* Nanoseconds to ticks: at least one, since zero means for ever. */
int	 nb_ticks(uint64_t nsec);

void	 nb_sync_init(void);
void	 nb_sync_fini(void);

int	 nb_mem_init(void);
void	 nb_mem_fini(void);
void	 nb_mem_trim(void);

int	 nb_thread_init(void);
void	 nb_thread_fini(void);
kauth_cred_t *nb_thread_cred(void);
bool	 nb_pagedaemon(void);	/* is the thread that? */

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

/*
 * As os_bdev_open, for a vnode that has been looked up already.  Takes over
 * the reference to it, also when it fails.
 */
int	 nb_bdev_open(struct vnode *vp, bool readonly, struct os_bdev **bp);
struct vnode *nb_bdev_vnode(struct os_bdev *b);

/* As in port/xport.h, whose Linux names would collide with ours. */
int	 xport_init(void);
void	 xport_fini(void);

#ifdef XPORT_SELFTEST
/* Of what port/ stands on, and if port is set of that as well. */
int	 nb_selftest(const char *device, bool port);
bool	 nb_st_alloc_fails(void);
void	 nb_st_alloc_count(long bytes);
unsigned long nb_reclaim_ask(unsigned long want);
#endif

#endif /* _OS_NETBSD_NB_IMPL_H_ */
