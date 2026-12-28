/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Counters of 64 bits for machines that cannot change so much at once, such
 * as 32-bit PowerPC and MIPS: a few locks, and the address says which.  Nobody
 * takes another lock while holding one of them.
 */

#include "os.h"
#include "sync.h"
#include <linux/atomic.h>
#include <linux/spinlock.h>

#ifndef XPORT_ATOMIC64_LOCKS

void
xport_sync_init(void)
{
}

#else

#define NLOCKS		16	/* a power of two; more only cost memory */

static struct {
	spinlock_t	lock;
} ____cacheline_aligned locks[NLOCKS];

/*
 * The first use of one of them can well be with a spin lock held, which is
 * more than a lock from DEFINE_SPINLOCK allows.
 */
void
xport_sync_init(void)
{
	unsigned int i;

	for (i = 0; i < NLOCKS; i++)
		spin_lock_init(&locks[i].lock);
}

static spinlock_t *
lock_of(const atomic64_t *v)
{
	uintptr_t a = (uintptr_t)v / sizeof(*v);

	return &locks[(a ^ a / NLOCKS) % NLOCKS].lock;
}

int64_t
xport_atomic64_read(const atomic64_t *v)
{
	spinlock_t *l = lock_of(v);
	int64_t n;

	spin_lock(l);
	n = v->counter;
	spin_unlock(l);
	return n;
}

void
xport_atomic64_set(atomic64_t *v, int64_t n)
{
	spinlock_t *l = lock_of(v);

	spin_lock(l);
	v->counter = n;
	spin_unlock(l);
}

int64_t
xport_atomic64_add(int64_t i, atomic64_t *v)
{
	spinlock_t *l = lock_of(v);
	int64_t n;

	spin_lock(l);
	n = v->counter = (int64_t)((uint64_t)v->counter + (uint64_t)i);
	spin_unlock(l);
	return n;
}

#endif
