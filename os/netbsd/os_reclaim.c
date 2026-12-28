/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Memory pressure.
 *
 * NetBSD does not tell a module that memory is short.  The page daemon frees
 * file pages and swaps, and the "pooldrain" thread then empties one pool per
 * round; there is no list of callbacks to be on (kmem's went away with the
 * change to vmem).  ZFS answers with a thread that compares uvm_availmem()
 * with uvmexp.freetarg once a second (arc.c, arc_reclaim_thread).
 *
 * This does the same, and does not have to wait for the second to pass in
 * two cases: when the pooldrain thread comes to one of our pools (os_mem.c
 * sets a drain hook), and when an allocation of ours fails.  Shrinking runs
 * in this thread only, so it may wait for I/O and take sleeping locks
 * without holding up the page daemon.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/atomic.h>
#include <sys/kmem.h>
#include <sys/queue.h>

#include <uvm/uvm.h>

struct os_reclaim {
	TAILQ_ENTRY(os_reclaim)	  link;
	const char		 *name;
	unsigned long		(*count)(void *);
	unsigned long		(*scan)(void *, unsigned long);
	void			 *arg;
};

/*
 * The part of a cache to ask for is count >> shift.  The first pass is
 * gentle; each pass that does not help asks for twice as much.
 */
#define NB_SHIFT_FIRST	6
#define NB_BATCH_MIN	32UL

static struct {
	kmutex_t		  lock;
	kcondvar_t		  work;
	kcondvar_t		  idle;
	TAILQ_HEAD(, os_reclaim)  list;
	struct os_reclaim	 *busy;	/* its callbacks are running */
	bool			  kicked;
	bool			  dying;
	os_thread_t		  thread;
} nb_rc;

/*
 * Called for every allocation while memory is short, so do not take the lock
 * when there is nothing to add.  A kick that is missed by looking too early
 * is made up for within a second.
 */
void
nb_reclaim_kick(void)
{

	if (atomic_load_relaxed(&nb_rc.kicked))
		return;
	mutex_spin_enter(&nb_rc.lock);
	atomic_store_relaxed(&nb_rc.kicked, true);
	cv_signal(&nb_rc.work);
	mutex_spin_exit(&nb_rc.lock);
}

bool
nb_reclaim_self(void)
{

	return curlwp == nb_rc.thread.nb_lwp;
}

static bool
nb_memory_short(void)
{

	return uvm_availmem(false) + uvmexp.paging < uvmexp.freetarg ||
	    uvm_km_va_starved_p();
}

static unsigned long
nb_reclaim_one(struct os_reclaim *r, int shift, unsigned long want)
{
	unsigned long n;

	n = (*r->count)(r->arg);
	if (n == 0)
		return 0;
	return (*r->scan)(r->arg, MIN(n, MAX(n >> shift, want)));
}

static unsigned long
nb_reclaim_pass(int shift, unsigned long want)
{
	struct os_reclaim *r;
	unsigned long freed = 0;

	mutex_spin_enter(&nb_rc.lock);
	TAILQ_FOREACH(r, &nb_rc.list, link) {
		nb_rc.busy = r;		/* keeps it on the list */
		mutex_spin_exit(&nb_rc.lock);
		freed += nb_reclaim_one(r, shift, want);
		mutex_spin_enter(&nb_rc.lock);
		nb_rc.busy = NULL;
		cv_broadcast(&nb_rc.idle);
	}
	mutex_spin_exit(&nb_rc.lock);
	return freed;
}

#ifdef XPORT_SELFTEST
/*
 * For tests, while memory is plenty and our thread has nothing to do: each
 * cache is asked for "want" objects in the thread that calls.
 */
unsigned long
nb_reclaim_ask(unsigned long want)
{

	return nb_reclaim_pass(sizeof(long) * NBBY - 1, want);
}
#endif

/*
 * One pass if somebody asked, and more for as long as memory is short and
 * there is something to give.
 */
static void
nb_reclaim_run(bool kicked)
{
	unsigned long freed;
	int shift = NB_SHIFT_FIRST;

	while (kicked || nb_memory_short()) {
		kicked = false;
		freed = nb_reclaim_pass(shift, NB_BATCH_MIN);
		if (freed != 0) {
			os_rcu_barrier();
			nb_mem_trim();
		} else if (shift == 0)
			break;
		if (shift > 0)
			shift--;
		if (atomic_load_relaxed(&nb_rc.dying))
			break;
	}
}

static void
nb_reclaim_thread(void *arg)
{
	bool kicked;

	mutex_spin_enter(&nb_rc.lock);
	while (!nb_rc.dying) {
		if (!nb_rc.kicked)
			(void)cv_timedwait(&nb_rc.work, &nb_rc.lock, hz);
		kicked = nb_rc.kicked;
		atomic_store_relaxed(&nb_rc.kicked, false);
		mutex_spin_exit(&nb_rc.lock);

		nb_reclaim_run(kicked);
		/* Not more than one round per tick, however often kicked. */
		(void)kpause("xfsrclm", false, 1, NULL);

		mutex_spin_enter(&nb_rc.lock);
	}
	mutex_spin_exit(&nb_rc.lock);
}

struct os_reclaim *
os_reclaim_register(const char *name, unsigned long (*count)(void *),
    unsigned long (*scan)(void *, unsigned long), void *arg)
{
	struct os_reclaim *r;

	r = kmem_zalloc(sizeof(*r), KM_SLEEP);
	r->name = name;
	r->count = count;
	r->scan = scan;
	r->arg = arg;

	mutex_spin_enter(&nb_rc.lock);
	TAILQ_INSERT_TAIL(&nb_rc.list, r, link);
	mutex_spin_exit(&nb_rc.lock);
	return r;
}

/* When this returns the callbacks are not running and will not run. */
void
os_reclaim_unregister(struct os_reclaim *r)
{

	KASSERT(!nb_reclaim_self());

	mutex_spin_enter(&nb_rc.lock);
	while (nb_rc.busy == r)
		cv_wait(&nb_rc.idle, &nb_rc.lock);
	TAILQ_REMOVE(&nb_rc.list, r, link);
	mutex_spin_exit(&nb_rc.lock);
	kmem_free(r, sizeof(*r));
}

/*
 * The locks come before the pools and go after them, because the pooldrain
 * thread may call nb_reclaim_kick for as long as there is a pool.
 */
void
nb_reclaim_init(void)
{

	memset(&nb_rc, 0, sizeof(nb_rc));
	mutex_init(&nb_rc.lock, MUTEX_DEFAULT, IPL_VM);
	cv_init(&nb_rc.work, "xfsrclm");
	cv_init(&nb_rc.idle, "xfsrclmw");
	TAILQ_INIT(&nb_rc.list);
}

void
nb_reclaim_fini(void)
{

	cv_destroy(&nb_rc.idle);
	cv_destroy(&nb_rc.work);
	mutex_destroy(&nb_rc.lock);
}

int
nb_reclaim_start(void)
{

	return os_thread_create(&nb_rc.thread, nb_reclaim_thread, NULL,
	    "xfsreclaim");
}

void
nb_reclaim_stop(void)
{

	KASSERT(TAILQ_EMPTY(&nb_rc.list));

	mutex_spin_enter(&nb_rc.lock);
	atomic_store_relaxed(&nb_rc.dying, true);
	cv_signal(&nb_rc.work);
	mutex_spin_exit(&nb_rc.lock);
	os_thread_join(&nb_rc.thread);
}
