/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "os.h"
#include <linux/rwsem.h>

/*
 * XFS asserts without the lock that somebody holds it, so what says so is
 * written with WRITE_ONCE.
 */

void
xport_rwsem_init(struct rw_semaphore *s)
{

	spin_lock_init(&s->lock);
	s->readers = 0;
	s->writer = false;
	s->waiters = (struct xport_waitlist){ NULL, NULL };
}

static bool
rwsem_free_for(const struct rw_semaphore *s, bool writer)
{

	return !s->writer && (!writer || s->readers == 0);
}

static void
rwsem_give(struct rw_semaphore *s, bool writer)
{

	if (writer)
		WRITE_ONCE(s->writer, true);
	else
		WRITE_ONCE(s->readers, s->readers + 1);
}

/*
 * Let in as many of those at the front as can hold it together.
 */
static void
rwsem_serve(struct rw_semaphore *s)
{
	struct xport_waiter *w;

	while ((w = s->waiters.first) != NULL &&
	    rwsem_free_for(s, w->writer)) {
		rwsem_give(s, w->writer);
		xport_waitlist_serve(&s->waiters);
	}
}

static bool
rwsem_take(struct rw_semaphore *s, bool writer)
{

	if (s->waiters.first != NULL || !rwsem_free_for(s, writer))
		return false;
	rwsem_give(s, writer);
	return true;
}

static void
rwsem_down(struct rw_semaphore *s, bool writer)
{

	spin_lock(&s->lock);
	if (!rwsem_take(s, writer))
		xport_waitlist_sleep(&s->waiters, &s->lock, writer);
	spin_unlock(&s->lock);
}

static int
rwsem_down_trylock(struct rw_semaphore *s, bool writer)
{
	bool taken;

	spin_lock(&s->lock);
	taken = rwsem_take(s, writer);
	spin_unlock(&s->lock);
	return taken;
}

void
xport_down_read(struct rw_semaphore *s)
{

	rwsem_down(s, false);
}

void
xport_down_write(struct rw_semaphore *s)
{

	rwsem_down(s, true);
}

int
xport_down_read_trylock(struct rw_semaphore *s)
{

	return rwsem_down_trylock(s, false);
}

int
xport_down_write_trylock(struct rw_semaphore *s)
{

	return rwsem_down_trylock(s, true);
}

void
xport_up_read(struct rw_semaphore *s)
{

	spin_lock(&s->lock);
	if (s->readers == 0)
		os_panic("up_read of %p, which has no reader", (void *)s);
	WRITE_ONCE(s->readers, s->readers - 1);
	rwsem_serve(s);
	spin_unlock(&s->lock);
}

static void
rwsem_end_write(struct rw_semaphore *s)
{

	if (!s->writer)
		os_panic("%p has no writer", (void *)s);
	WRITE_ONCE(s->writer, false);
}

void
xport_up_write(struct rw_semaphore *s)
{

	spin_lock(&s->lock);
	rwsem_end_write(s);
	rwsem_serve(s);
	spin_unlock(&s->lock);
}

/*
 * From writer to reader with no other writer in between.
 */
void
xport_downgrade_write(struct rw_semaphore *s)
{

	spin_lock(&s->lock);
	rwsem_give(s, false);
	rwsem_end_write(s);
	rwsem_serve(s);
	spin_unlock(&s->lock);
}

bool
xport_rwsem_is_write_locked(struct rw_semaphore *s)
{

	return READ_ONCE(s->writer);
}

/*
 * With the lock, or a downgrade could be caught between the two.
 */
bool
xport_rwsem_is_locked(struct rw_semaphore *s)
{
	bool locked;

	spin_lock(&s->lock);
	locked = s->writer || s->readers != 0;
	spin_unlock(&s->lock);
	return locked;
}

bool
xport_rwsem_held(struct rw_semaphore *s)
{

	return xport_rwsem_is_locked(s);
}
