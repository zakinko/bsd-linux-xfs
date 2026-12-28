/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_COMPLETION_H_
#define _PORT_LINUX_COMPLETION_H_

#include "waitlist.h"
#include <linux/spinlock.h>

/*
 * Something one waits for once for each time it happened.  complete may be
 * called in completion context.  Whoever returns from wait_for_completion may
 * free the thing at once.
 */
struct completion {
	spinlock_t		lock;
	unsigned int		done;
	struct xport_waitlist	waiters;
};

/*
 * Set up in place and then assigned to itself: a system may not allow a lock
 * to move, and it does not.
 */
#define COMPLETION_INITIALIZER_ONSTACK(c)	__extension__ ({	\
	init_completion(&(c));						\
	(c);								\
})
#define DECLARE_COMPLETION_ONSTACK(c)					\
	struct completion c = COMPLETION_INITIALIZER_ONSTACK(c)

#define init_completion(c)		xport_init_completion(c)
#define reinit_completion(c)		xport_reinit_completion(c)
#define complete(c)			xport_complete(c)
#define wait_for_completion(c)		xport_wait_for_completion(c)
#define try_wait_for_completion(c)	xport_try_wait_for_completion(c)
#define completion_done(c)		xport_completion_done(c)

void	 xport_init_completion(struct completion *);
void	 xport_reinit_completion(struct completion *);
void	 xport_complete(struct completion *);
void	 xport_wait_for_completion(struct completion *);
bool	 xport_try_wait_for_completion(struct completion *);
bool	 xport_completion_done(struct completion *);

#endif /* _PORT_LINUX_COMPLETION_H_ */
