/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RCUPDATE_H_
#define _PORT_LINUX_RCUPDATE_H_

#include "os.h"
#include <linux/types.h>
#include <linux/compiler.h>

/*
 * See os.h.  The callbacks run in a thread, where Linux would run them in an
 * interrupt.
 */
struct callback_head {
	struct os_rcu	os;
	void		(*func)(struct callback_head *);
};
#define rcu_head	callback_head

void	 xport_call_rcu(struct callback_head *,
	    void (*)(struct callback_head *));
void	 xport_kfree_rcu(const void *);

#define rcu_read_lock()		os_rcu_enter()
#define rcu_read_unlock()	os_rcu_exit()
#define synchronize_rcu()	os_rcu_synchronize()
#define rcu_barrier()		os_rcu_barrier()
#define call_rcu(h, fn)		xport_call_rcu(h, fn)
#define kfree_rcu_mightsleep(p)	xport_kfree_rcu(p)

/* Only used to assert, and os.h cannot tell. */
#define rcu_read_lock_held()	(true)

#define rcu_access_pointer(p)	__atomic_load_n(&(p), __ATOMIC_RELAXED)
#define rcu_dereference(p)	__atomic_load_n(&(p), __ATOMIC_ACQUIRE)
#define rcu_assign_pointer(p, v)	\
	__atomic_store_n(&(p), v, __ATOMIC_RELEASE)

#endif /* _PORT_LINUX_RCUPDATE_H_ */
