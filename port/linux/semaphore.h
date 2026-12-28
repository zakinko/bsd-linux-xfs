/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SEMAPHORE_H_
#define _PORT_LINUX_SEMAPHORE_H_

#include "waitlist.h"
#include <linux/spinlock.h>

/*
 * A counting semaphore.  It has no owner: XFS locks a buffer in one thread
 * and unlocks it in another, or in completion context.  XFS reads "count" to
 * see whether a buffer is locked.
 */
struct semaphore {
	spinlock_t		lock;
	int			count;
	struct xport_waitlist	waiters;
};

#define sema_init(s, n)		xport_sema_init(s, n)
#define down(s)			xport_down(s)
#define down_trylock(s)		xport_down_trylock(s)
#define up(s)			xport_up(s)

void	 xport_sema_init(struct semaphore *, int);
void	 xport_down(struct semaphore *);
int	 xport_down_trylock(struct semaphore *);	/* 0 if taken */
void	 xport_up(struct semaphore *);			/* completion too */

#endif /* _PORT_LINUX_SEMAPHORE_H_ */
