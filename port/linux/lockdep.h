/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LOCKDEP_H_
#define _PORT_LINUX_LOCKDEP_H_

/*
 * Linux's checker of lock order.  The systems have their own, below os.h, so
 * the classes mean nothing here.  "Is it held" is another matter: with
 * XPORT_DEBUG the assertions ask the lock.
 */

struct lock_class_key {
	char	unused;
};

#define lockdep_set_class(l, k)	((void)(l), (void)(k))
#define lockdep_set_class_and_subclass(l, k, s)	\
	((void)(l), (void)(k), (void)(s))
#define SINGLE_DEPTH_NESTING	1

struct spinlock;
struct mutex;
struct rw_semaphore;
void	 xport_lockdep_fail(const char *, const char *, int);
_Bool	 xport_spin_held(struct spinlock *);
_Bool	 xport_mutex_held(struct mutex *);
_Bool	 xport_rwsem_held(struct rw_semaphore *);

#ifdef XPORT_DEBUG
#define lockdep_assert_held(l)	do {					\
	if (!_Generic((l),						\
	    struct spinlock *: xport_spin_held,				\
	    struct mutex *: xport_mutex_held,				\
	    struct rw_semaphore *: xport_rwsem_held)(l))		\
		xport_lockdep_fail(#l, __FILE__, __LINE__);		\
} while (0)
#else
#define lockdep_assert_held(l)	((void)(l))
#endif

#endif /* _PORT_LINUX_LOCKDEP_H_ */
