/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RWSEM_H_
#define _PORT_LINUX_RWSEM_H_

#include "waitlist.h"
#include <linux/spinlock.h>

/*
 * Many readers or one writer, served in the order they came: a reader waits
 * behind a writer that was there first, so a thread must not take one for
 * reading twice.
 */
struct rw_semaphore {
	spinlock_t		lock;
	unsigned int		readers;
	bool			writer;
	struct xport_waitlist	waiters;
};

#define init_rwsem(s)			xport_rwsem_init(s)
#define down_read(s)			xport_down_read(s)
#define down_read_nested(s, c)		((void)(c), xport_down_read(s))
#define down_read_trylock(s)		xport_down_read_trylock(s)
#define up_read(s)			xport_up_read(s)
#define down_write(s)			xport_down_write(s)
#define down_write_nested(s, c)		((void)(c), xport_down_write(s))
#define down_write_trylock(s)		xport_down_write_trylock(s)
#define up_write(s)			xport_up_write(s)
#define downgrade_write(s)		xport_downgrade_write(s)

void	 xport_rwsem_init(struct rw_semaphore *);
void	 xport_down_read(struct rw_semaphore *);
int	 xport_down_read_trylock(struct rw_semaphore *);	/* 1 if taken */
void	 xport_up_read(struct rw_semaphore *);
void	 xport_down_write(struct rw_semaphore *);
int	 xport_down_write_trylock(struct rw_semaphore *);	/* 1 if taken */
void	 xport_up_write(struct rw_semaphore *);
void	 xport_downgrade_write(struct rw_semaphore *);

bool	 xport_rwsem_is_locked(struct rw_semaphore *);
bool	 xport_rwsem_is_write_locked(struct rw_semaphore *);

/*
 * Whether anybody holds it.  Not whether the caller does: XFS asserts this in
 * a worker while the thread that waits for the worker is the holder.
 */
#define rwsem_is_locked(s)	xport_rwsem_is_locked(s)

#define rwsem_assert_held(s)	do {					\
	if (unlikely(!xport_rwsem_is_locked(s)))			\
		xport_lockdep_fail(#s, __FILE__, __LINE__);		\
} while (0)
#define rwsem_assert_held_write(s)	do {				\
	if (unlikely(!xport_rwsem_is_write_locked(s)))			\
		xport_lockdep_fail(#s, __FILE__, __LINE__);		\
} while (0)
#define rwsem_assert_held_write_nolockdep(s)	rwsem_assert_held_write(s)

#endif /* _PORT_LINUX_RWSEM_H_ */
