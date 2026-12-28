/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Threads that wait their turn for a lock or an event.  Whoever has something
 * to give hands it to the thread at the front, so nobody can snatch it on the
 * way and nobody waits for ever.
 *
 * The spin lock of the object guards the list.  A waiter lives on its
 * thread's stack; it does not leave before it has the spin lock again, so it
 * is there for as long as the other side looks at it.
 */

#ifndef _PORT_WAITLIST_H_
#define _PORT_WAITLIST_H_

#include "os.h"

struct spinlock;
struct xport_waiter;

struct xport_waitlist {
	struct xport_waiter	*first;		/* both NULL if empty */
	struct xport_waiter	*last;
};

struct xport_waiter {
	struct xport_waiter	*next;
	os_cv_t			 cv;
	bool			 writer;
	bool			 served;
};

/* Sleep until served.  The lock is held before and after. */
void	 xport_waitlist_sleep(struct xport_waitlist *, struct spinlock *,
	    bool writer);
/* Serve the first one. */
void	 xport_waitlist_serve(struct xport_waitlist *);

#endif /* _PORT_WAITLIST_H_ */
