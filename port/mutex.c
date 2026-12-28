/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "os.h"
#include <linux/mutex.h>

void
xport_mutex_init(struct mutex *m)
{

	os_mutex_init(&m->os, "xfsmutex");
	m->locked = 0;
	smp_store_release(&m->state, XPORT_SPIN_READY);
}

/*
 * The first use of one from DEFINE_MUTEX, as xport_spin_init_once.
 */
static void
mutex_init_once(struct mutex *m)
{
	unsigned int was;

	was = cmpxchg(&m->state, XPORT_SPIN_NEW, XPORT_SPIN_BUSY);
	if (was == XPORT_SPIN_NEW) {
		xport_mutex_init(m);
		return;
	}
	if (was != XPORT_SPIN_BUSY && was != XPORT_SPIN_READY)
		os_panic("mutex %p was never set up", (void *)m);
	while (smp_load_acquire(&m->state) != XPORT_SPIN_READY)
		os_yield();
}

static void
mutex_check(struct mutex *m)
{

	if (unlikely(smp_load_acquire(&m->state) != XPORT_SPIN_READY))
		mutex_init_once(m);
}

void
xport_mutex_destroy(struct mutex *m)
{

	if (m->state == XPORT_SPIN_READY)
		os_mutex_destroy(&m->os);
	m->state = XPORT_SPIN_NEW;
}

void
xport_mutex_lock(struct mutex *m)
{

	mutex_check(m);
	os_mutex_enter(&m->os);
	WRITE_ONCE(m->locked, 1);
}

int
xport_mutex_trylock(struct mutex *m)
{

	mutex_check(m);
	if (!os_mutex_tryenter(&m->os))
		return 0;
	WRITE_ONCE(m->locked, 1);
	return 1;
}

void
xport_mutex_unlock(struct mutex *m)
{

	WRITE_ONCE(m->locked, 0);
	os_mutex_exit(&m->os);
}

bool
xport_mutex_held(struct mutex *m)
{

	return m->state == XPORT_SPIN_READY && os_mutex_owned(&m->os);
}
