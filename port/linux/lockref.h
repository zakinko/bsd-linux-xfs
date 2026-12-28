/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LOCKREF_H_
#define _PORT_LINUX_LOCKREF_H_

#include <linux/spinlock.h>

/*
 * A reference count and the lock that guards it.  XFS changes the count
 * itself while it holds the lock.  A dead one gives out no more references.
 */
struct lockref {
	spinlock_t	lock;
	int		count;
};

#define XPORT_LOCKREF_DEAD	(-128)

#define lockref_init		xport_lockref_init
#define lockref_get		xport_lockref_get
#define lockref_get_not_dead	xport_lockref_get_not_dead
#define lockref_put_or_lock	xport_lockref_put_or_lock
#define lockref_mark_dead	xport_lockref_mark_dead

void	 lockref_init(struct lockref *);
void	 lockref_get(struct lockref *);
bool	 lockref_get_not_dead(struct lockref *);
bool	 lockref_put_or_lock(struct lockref *);
void	 lockref_mark_dead(struct lockref *);

static inline bool
lockref_is_dead(const struct lockref *r)
{
	return READ_ONCE(r->count) < 0;
}

#endif /* _PORT_LINUX_LOCKREF_H_ */
