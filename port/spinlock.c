/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What spin locks need beyond os.h, and the counters that go with one.
 */

#include "os.h"
#include "report.h"
#include <linux/spinlock.h>
#include <linux/lockref.h>
#include <linux/refcount.h>

#ifdef XPORT_TSAN
unsigned int xport_fence;
#endif

void
xport_spin_init(spinlock_t *l)
{

	os_spin_init(&l->os, "xfsspin");
	smp_store_release(&l->state, XPORT_SPIN_READY);
}

/*
 * The first use of a lock from DEFINE_SPINLOCK.  Several threads may get here
 * at the same time.
 */
void
xport_spin_init_once(spinlock_t *l)
{
	unsigned int was;

	was = cmpxchg(&l->state, XPORT_SPIN_NEW, XPORT_SPIN_BUSY);
	if (was == XPORT_SPIN_NEW) {
		xport_spin_init(l);
		return;
	}
	if (was != XPORT_SPIN_BUSY && was != XPORT_SPIN_READY)
		os_panic("spin lock %p was never set up", (void *)l);
	while (smp_load_acquire(&l->state) != XPORT_SPIN_READY)
		os_yield();
}

void
xport_spin_not_held(const char *what, const char *file, int line)
{

	os_panic("%s:%d: %s is not held", file, line, what);
}

bool
xport_spin_held(struct spinlock *l)
{

	return os_spin_owned(&l->os);
}

void
xport_lockdep_fail(const char *what, const char *file, int line)
{

	xport_report("%s:%d: %s is not held", file, line, what);
}

/*
 * Only the last reference needs the lock, but then it has to be held before
 * the count is seen to be zero.
 */
bool
xport_dec_and_lock(atomic_t *v, spinlock_t *l)
{

	if (atomic_add_unless(v, -1, 1))
		return false;
	spin_lock(l);
	if (atomic_dec_and_test(v))
		return true;
	spin_unlock(l);
	return false;
}

void
refcount_bad(refcount_t *r)
{

	atomic_set(&r->refs, -0x40000000);
	xport_report("reference count %p went wrong; leaking the object",
	    (void *)r);
}

void
lockref_init(struct lockref *r)
{

	spin_lock_init(&r->lock);
	r->count = 1;
}

static void
lockref_add(struct lockref *r, int n)
{

	WRITE_ONCE(r->count, r->count + n);
}

void
lockref_get(struct lockref *r)
{

	spin_lock(&r->lock);
	lockref_add(r, 1);
	spin_unlock(&r->lock);
}

bool
lockref_get_not_dead(struct lockref *r)
{
	bool alive;

	spin_lock(&r->lock);
	alive = !lockref_is_dead(r);
	if (alive)
		lockref_add(r, 1);
	spin_unlock(&r->lock);
	return alive;
}

/*
 * Give a reference back.  If it is the last one leave the count alone and
 * return false with the lock held, for the caller to decide.
 */
bool
lockref_put_or_lock(struct lockref *r)
{

	spin_lock(&r->lock);
	if (r->count <= 1)
		return false;
	lockref_add(r, -1);
	spin_unlock(&r->lock);
	return true;
}

/* The lock is held. */
void
lockref_mark_dead(struct lockref *r)
{

	assert_spin_locked(&r->lock);
	WRITE_ONCE(r->count, XPORT_LOCKREF_DEAD);
}
