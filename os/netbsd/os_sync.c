/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Locks and condition variables.
 *
 * The locks are our own.  Linux has nothing to undo an init, so memory goes
 * back with locks in it, and is used again; a kernel with LOCKDEBUG panics
 * when that happens to a kmutex_t.  Spin locks share the count of spin mutexes held
 * by this CPU with mutex(9), so both kinds may be released in any order, and
 * the scheduler panics if somebody sleeps with one of ours as well.
 *
 * They block IPL_VM.  I/O completion itself would do with less: biodone()
 * hands anything that arrives in a hardware interrupt to a SOFTINT_BIO soft
 * interrupt before it calls b_iodone (vfs_bio.c), and callouts run in one
 * too.  But IPL_VM is what kmem and pool caches use, which are called with
 * these locks held.
 *
 * A condition variable needs a kmutex_t to sleep.  It gets one of a few that
 * are picked by address.  Whoever waits takes it before he gives up the spin
 * lock, and whoever wakes takes it too, so no wakeup falls in between.
 *
 * A mutex is a word with its owner, which is all that is touched while nobody
 * waits, and a condition variable for when somebody does.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/atomic.h>
#include <sys/cpu.h>
#include <sys/intr.h>
#include <sys/lock.h>

#define NB_WAITERS	((uintptr_t)1)	/* in the owner of a mutex */

#define NB_NCVLOCK	64		/* a power of two */

/* Spins until the holder must be dead or wait for us; some tens of seconds. */
#define NB_SPINOUT	0x20000000U

static struct {
	kmutex_t	 lock;
} __aligned(COHERENCY_UNIT) nb_cvlock[NB_NCVLOCK];

static inline kcondvar_t *
nb_cv(os_cv_t *cv)
{

	return (kcondvar_t *)cv;
}

static inline kmutex_t *
nb_cvlock_of(os_cv_t *cv)
{
	const uintptr_t a = (uintptr_t)cv;

	return &nb_cvlock[((a >> 4) ^ (a >> 12)) & (NB_NCVLOCK - 1)].lock;
}

void
nb_sync_init(void)
{
	int i;

	for (i = 0; i < NB_NCVLOCK; i++)
		mutex_init(&nb_cvlock[i].lock, MUTEX_DEFAULT, IPL_VM);
}

void
nb_sync_fini(void)
{
	int i;

	for (i = 0; i < NB_NCVLOCK; i++)
		mutex_destroy(&nb_cvlock[i].lock);
}

static inline struct lwp *
nb_mutex_owner(os_mutex_t *m)
{
	const uintptr_t w = (uintptr_t)atomic_load_relaxed(&m->nb_owner);

	return (struct lwp *)(w & ~NB_WAITERS);
}

void
os_mutex_init(os_mutex_t *m, const char *name)
{

	m->nb_owner = NULL;
	cv_init(nb_cv(&m->nb_cv), name);
}

void
os_mutex_destroy(os_mutex_t *m)
{

	KASSERT(m->nb_owner == NULL);
	cv_destroy(nb_cv(&m->nb_cv));
}

bool
os_mutex_tryenter(os_mutex_t *m)
{

	if (atomic_cas_ptr(&m->nb_owner, NULL, curlwp) != NULL)
		return false;
	membar_acquire();
	return true;
}

/*
 * The mark is made under the lock that os_mutex_exit takes when it sees the
 * mark, so it cannot go by before we sleep.
 */
static void
nb_mutex_wait(os_mutex_t *m)
{
	kmutex_t *lock = nb_cvlock_of(&m->nb_cv);
	void *owner, *marked;

	mutex_spin_enter(lock);
	while (!os_mutex_tryenter(m)) {
		owner = atomic_load_relaxed(&m->nb_owner);
		if (owner == NULL)
			continue;
		marked = (void *)((uintptr_t)owner | NB_WAITERS);
		if (atomic_cas_ptr(&m->nb_owner, owner, marked) == owner)
			cv_wait(nb_cv(&m->nb_cv), lock);
	}
	mutex_spin_exit(lock);
}

void
os_mutex_enter(os_mutex_t *m)
{

	NB_ASSERT_SLEEPABLE();
	KASSERTMSG(!os_mutex_owned(m), "mutex %p is ours already", m);
	if (!os_mutex_tryenter(m))
		nb_mutex_wait(m);
}

/*
 * Once there is no owner somebody else may take the mutex and free it, so
 * that comes last.  Those who wait start over, and mark it again.
 */
void
os_mutex_exit(os_mutex_t *m)
{
	kmutex_t *lock;

	KASSERTMSG(os_mutex_owned(m), "mutex %p is not ours", m);
	membar_release();
	if (atomic_cas_ptr(&m->nb_owner, curlwp, NULL) == curlwp)
		return;

	lock = nb_cvlock_of(&m->nb_cv);
	mutex_spin_enter(lock);
	cv_broadcast(nb_cv(&m->nb_cv));
	atomic_store_release(&m->nb_owner, NULL);
	mutex_spin_exit(lock);
}

bool
os_mutex_owned(os_mutex_t *m)
{

	return nb_mutex_owner(m) == curlwp;
}

/*
 * The first spin lock taken on a CPU remembers the level to go back to, and
 * the last one released goes back.  See MUTEX_SPIN_SPLRAISE in kern_mutex.c.
 */
static inline void
nb_spin_block(void)
{
	const int s = splvm();
	struct cpu_info *ci = curcpu();

	if (ci->ci_mtx_count-- == 0)
		ci->ci_mtx_oldspl = s;
	__insn_barrier();
}

static inline void
nb_spin_unblock(void)
{
	struct cpu_info *ci = curcpu();
	const int s = ci->ci_mtx_oldspl;

	__insn_barrier();
	if (++ci->ci_mtx_count == 0)
		splx(s);
}

static inline bool
nb_spin_grab(os_spin_t *s)
{

	if (atomic_cas_ptr(&s->nb_owner, NULL, curcpu()) != NULL)
		return false;
	membar_acquire();
	return true;
}

void
os_spin_init(os_spin_t *s, const char *name)
{

	s->nb_owner = NULL;
}

void
os_spin_destroy(os_spin_t *s)
{

	KASSERT(s->nb_owner == NULL);
}

void
os_spin_enter(os_spin_t *s)
{
	unsigned int spins = 0;

	nb_spin_block();
	KASSERTMSG(!os_spin_owned(s), "spin lock %p is ours already", s);
	while (!nb_spin_grab(s)) {
		while (atomic_load_relaxed(&s->nb_owner) != NULL) {
			SPINLOCK_BACKOFF_HOOK;
			if (++spins == NB_SPINOUT)
				panic("xfs: spin lock %p stays held", s);
		}
	}
}

bool
os_spin_tryenter(os_spin_t *s)
{

	nb_spin_block();
	if (nb_spin_grab(s))
		return true;
	nb_spin_unblock();
	return false;
}

void
os_spin_exit(os_spin_t *s)
{

	KASSERTMSG(os_spin_owned(s), "spin lock %p is not ours", s);
	atomic_store_release(&s->nb_owner, NULL);
	nb_spin_unblock();
}

/*
 * Whoever holds a spin lock stays on his CPU, and nobody else runs there who
 * could ask.
 */
bool
os_spin_owned(os_spin_t *s)
{
	bool owned;

	kpreempt_disable();
	owned = atomic_load_relaxed(&s->nb_owner) == curcpu();
	kpreempt_enable();
	return owned;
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

/* From the spin lock to the lock that the wait gives up, and back. */
static kmutex_t *
nb_wait_begin(os_cv_t *cv, os_spin_t *s)
{
	kmutex_t *lock = nb_cvlock_of(cv);

	KASSERTMSG(!cpu_softintr_p(), "waiting in a completion");
	KASSERTMSG(curlwp->l_nopreempt == 0, "waiting in an RCU reader");
	mutex_spin_enter(lock);
	os_spin_exit(s);
	return lock;
}

static void
nb_wait_end(kmutex_t *lock, os_spin_t *s)
{

	mutex_spin_exit(lock);
	os_spin_enter(s);
}

void
os_cv_wait(os_cv_t *cv, os_spin_t *s)
{
	kmutex_t *lock = nb_wait_begin(cv, s);

	cv_wait(nb_cv(cv), lock);
	nb_wait_end(lock, s);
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
	kmutex_t *lock = nb_wait_begin(cv, s);
	int error;

	error = cv_timedwait(nb_cv(cv), lock, nb_ticks(nsec));
	nb_wait_end(lock, s);
	return error == 0;
}

bool
os_cv_wait_sig(os_cv_t *cv, os_spin_t *s)
{
	kmutex_t *lock = nb_wait_begin(cv, s);
	int error;

	error = cv_wait_sig(nb_cv(cv), lock);
	nb_wait_end(lock, s);
	return error == 0;
}

void
os_cv_signal(os_cv_t *cv)
{
	kmutex_t *lock = nb_cvlock_of(cv);

	mutex_spin_enter(lock);
	cv_signal(nb_cv(cv));
	mutex_spin_exit(lock);
}

void
os_cv_broadcast(os_cv_t *cv)
{
	kmutex_t *lock = nb_cvlock_of(cv);

	mutex_spin_enter(lock);
	cv_broadcast(nb_cv(cv));
	mutex_spin_exit(lock);
}
