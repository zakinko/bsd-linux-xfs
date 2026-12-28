/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Semaphores and completions: a count, and threads that wait for it.
 */

#include "os.h"
#include <linux/semaphore.h>
#include <linux/completion.h>

void
xport_sema_init(struct semaphore *s, int n)
{

	spin_lock_init(&s->lock);
	s->count = n;
	s->waiters = (struct xport_waitlist){ NULL, NULL };
}

/*
 * XFS looks at the count without the lock.
 */
static bool
sema_take(struct semaphore *s)
{

	if (s->count <= 0)
		return false;
	WRITE_ONCE(s->count, s->count - 1);
	return true;
}

void
xport_down(struct semaphore *s)
{

	spin_lock(&s->lock);
	if (!sema_take(s))
		xport_waitlist_sleep(&s->waiters, &s->lock, true);
	spin_unlock(&s->lock);
}

int
xport_down_trylock(struct semaphore *s)
{
	bool taken;

	spin_lock(&s->lock);
	taken = sema_take(s);
	spin_unlock(&s->lock);
	return taken ? 0 : 1;
}

/*
 * With somebody waiting the count stays as it is: it goes straight to him.
 */
void
xport_up(struct semaphore *s)
{

	spin_lock(&s->lock);
	if (s->waiters.first != NULL)
		xport_waitlist_serve(&s->waiters);
	else
		WRITE_ONCE(s->count, s->count + 1);
	spin_unlock(&s->lock);
}

void
xport_init_completion(struct completion *c)
{

	spin_lock_init(&c->lock);
	c->done = 0;
	c->waiters = (struct xport_waitlist){ NULL, NULL };
}

void
xport_reinit_completion(struct completion *c)
{

	spin_lock(&c->lock);
	c->done = 0;
	spin_unlock(&c->lock);
}

static bool
completion_take(struct completion *c)
{

	if (c->done == 0)
		return false;
	c->done--;
	return true;
}

void
xport_complete(struct completion *c)
{

	spin_lock(&c->lock);
	if (c->waiters.first != NULL)
		xport_waitlist_serve(&c->waiters);
	else
		c->done++;
	spin_unlock(&c->lock);
}

void
xport_wait_for_completion(struct completion *c)
{

	spin_lock(&c->lock);
	if (!completion_take(c))
		xport_waitlist_sleep(&c->waiters, &c->lock, true);
	spin_unlock(&c->lock);
}

bool
xport_try_wait_for_completion(struct completion *c)
{
	bool taken;

	spin_lock(&c->lock);
	taken = completion_take(c);
	spin_unlock(&c->lock);
	return taken;
}

bool
xport_completion_done(struct completion *c)
{
	bool done;

	spin_lock(&c->lock);
	done = c->done != 0;
	spin_unlock(&c->lock);
	return done;
}
