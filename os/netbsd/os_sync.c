/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Locks and condition variables.
 *
 * os_spin_t is a spin mutex at IPL_VM.  I/O completion itself would do with
 * less: biodone() hands anything that arrives in a hardware interrupt to a
 * SOFTINT_BIO soft interrupt before it calls b_iodone (vfs_bio.c), and
 * callouts run in one too.  But any level below IPL_VM makes mutex_init
 * choose an adaptive mutex, and to wait for one of those is to sleep.  XFS
 * takes spin locks inside RCU readers, which must not sleep, because
 * os_rcu_synchronize would then miss them.  IPL_VM is the lowest level that
 * spins, and kmem and pool caches may still be used under it.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

static inline kmutex_t *
nb_mutex(os_mutex_t *m)
{

	return (kmutex_t *)m;
}

static inline kmutex_t *
nb_spin(os_spin_t *s)
{

	return (kmutex_t *)s;
}

static inline kcondvar_t *
nb_cv(os_cv_t *cv)
{

	return (kcondvar_t *)cv;
}

void
os_mutex_init(os_mutex_t *m, const char *name)
{

	mutex_init(nb_mutex(m), MUTEX_DEFAULT, IPL_NONE);
}

void
os_mutex_destroy(os_mutex_t *m)
{

	mutex_destroy(nb_mutex(m));
}

void
os_mutex_enter(os_mutex_t *m)
{

	NB_ASSERT_SLEEPABLE();
	mutex_enter(nb_mutex(m));
}

bool
os_mutex_tryenter(os_mutex_t *m)
{

	return mutex_tryenter(nb_mutex(m)) != 0;
}

void
os_mutex_exit(os_mutex_t *m)
{

	mutex_exit(nb_mutex(m));
}

bool
os_mutex_owned(os_mutex_t *m)
{

	return mutex_owned(nb_mutex(m)) != 0;
}

void
os_spin_init(os_spin_t *s, const char *name)
{

	mutex_init(nb_spin(s), MUTEX_DEFAULT, IPL_VM);
}

void
os_spin_destroy(os_spin_t *s)
{

	mutex_destroy(nb_spin(s));
}

void
os_spin_enter(os_spin_t *s)
{

	mutex_spin_enter(nb_spin(s));
}

bool
os_spin_tryenter(os_spin_t *s)
{

	return mutex_tryenter(nb_spin(s)) != 0;
}

void
os_spin_exit(os_spin_t *s)
{

	mutex_spin_exit(nb_spin(s));
}

/*
 * A spin mutex does not know its owner.  This says that somebody holds it,
 * so it can only be used to assert that the lock is held, never that it is
 * not.
 */
bool
os_spin_owned(os_spin_t *s)
{

	return mutex_owned(nb_spin(s)) != 0;
}

/* The name is not copied. */
void
os_cv_init(os_cv_t *cv, const char *name)
{

	cv_init(nb_cv(cv), name);
}

void
os_cv_destroy(os_cv_t *cv)
{

	cv_destroy(nb_cv(cv));
}

void
os_cv_wait(os_cv_t *cv, os_spin_t *s)
{

	KASSERT(!kpreempt_disabled());
	cv_wait(nb_cv(cv), nb_spin(s));
}

int
nb_ticks(uint64_t nsec)
{
	const uint64_t tick_ns = 1000000000 / hz;
	uint64_t ticks;

	/*
	 * One more than the quotient, because the tick we are in is already
	 * partly over, and a wait must not end early.
	 */
	ticks = howmany(nsec / 1000, tick_ns / 1000) + 1;
	return (int)MIN(ticks, (uint64_t)INT_MAX);
}

bool
os_cv_timedwait(os_cv_t *cv, os_spin_t *s, uint64_t nsec)
{

	KASSERT(!kpreempt_disabled());
	return cv_timedwait(nb_cv(cv), nb_spin(s), nb_ticks(nsec)) == 0;
}

bool
os_cv_wait_sig(os_cv_t *cv, os_spin_t *s)
{

	KASSERT(!kpreempt_disabled());
	return cv_wait_sig(nb_cv(cv), nb_spin(s)) == 0;
}

void
os_cv_signal(os_cv_t *cv)
{

	cv_signal(nb_cv(cv));
}

void
os_cv_broadcast(os_cv_t *cv)
{

	cv_broadcast(nb_cv(cv));
}
