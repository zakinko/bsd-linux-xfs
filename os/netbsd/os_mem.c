/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Memory.
 *
 * kmem does not align an object to its size, and with DIAGNOSTIC it adds a
 * word that would spoil it if it did.  XFS does I/O straight from small
 * allocations, so powers of two up to a page come from pool caches of our
 * own.  So do whole pages up to NB_MAXSHIFT, rounded up to a power of two,
 * which must start at a page; kmem uses its own pools there too, but promises
 * nothing.  Beyond that kmem maps whole pages.  Everything else is kmem's, through the entry points that may be used
 * at IPL_VM, since objects are freed in completion context.
 *
 * OS_M_NOFS needs nothing here.  To wait for memory is to wait for the page
 * daemon and for the reclaim thread, and never to run file system code in
 * the thread that asked.  What it does demand is that neither of those two
 * waits for a transaction; see NOTES.md.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/atomic.h>
#include <sys/bitops.h>
#include <sys/kmem.h>
#include <sys/pool.h>

#include <uvm/uvm_extern.h>

#define NB_MINSHIFT	3
#define NB_MAXSHIFT	16
#define NB_NCACHE	(NB_MAXSHIFT - NB_MINSHIFT + 1)

static struct {
	pool_cache_t	 pc;
	char		 name[16];
} nb_cache[NB_NCACHE];

#ifdef DIAGNOSTIC
static volatile unsigned long nb_kmem_out;
#define NB_KMEM_COUNT(n)	atomic_add_long(&nb_kmem_out, (n))
#else
#define NB_KMEM_COUNT(n)	__nothing
#endif

/*
 * Pools are asked to give back pages when the page daemon finds memory or
 * kernel address space short.  That is the moment to shrink our own caches.
 */
static void
nb_mem_drain(void *arg, int flags)
{

	/* nb_mem_trim comes this way too. */
	if (!nb_reclaim_self())
		nb_reclaim_kick();
}

int
nb_mem_init(void)
{
	size_t size;
	int i;

	if (PAGE_SHIFT != OS_PAGE_SHIFT) {
		printf("xfs: built for pages of %u bytes, not %u\n",
		    1U << OS_PAGE_SHIFT, (unsigned int)PAGE_SIZE);
		return EPROGMISMATCH;
	}

	for (i = 0; i < NB_NCACHE; i++) {
		size = (size_t)1 << (i + NB_MINSHIFT);
		snprintf(nb_cache[i].name, sizeof(nb_cache[i].name),
		    "xfs%zu", size);
		nb_cache[i].pc = pool_cache_init(size,
		    MIN(size, PAGE_SIZE), 0, 0, nb_cache[i].name, NULL,
		    IPL_VM, NULL, NULL, NULL);
		pool_cache_set_drain_hook(nb_cache[i].pc, nb_mem_drain, NULL);
	}
	return 0;
}

/* A pool that still has objects out makes pool_destroy panic. */
void
nb_mem_fini(void)
{
	int i;

	for (i = 0; i < NB_NCACHE; i++)
		pool_cache_destroy(nb_cache[i].pc);
#ifdef DIAGNOSTIC
	KASSERTMSG(nb_kmem_out == 0, "xfs: %lu bytes not freed", nb_kmem_out);
#endif
}

/* Give the pages that shrinking emptied back to the system. */
void
nb_mem_trim(void)
{
	int i;

	for (i = 0; i < NB_NCACHE; i++)
		pool_cache_reclaim(nb_cache[i].pc);
}

static pool_cache_t
nb_cache_for(size_t size)
{

	if (size > (size_t)1 << NB_MAXSHIFT)
		return NULL;
	if (!powerof2(size) && (size & PAGE_MASK) != 0)
		return NULL;
	if (size <= 1 << NB_MINSHIFT)
		return nb_cache[0].pc;
	return nb_cache[ilog2(size - 1) + 1 - NB_MINSHIFT].pc;
}

static void *
nb_alloc(size_t size, bool sleep)
{
	pool_cache_t pc = nb_cache_for(size);
	void *p;

	if (pc != NULL)
		return pool_cache_get(pc, sleep ? PR_WAITOK : PR_NOWAIT);
	p = kmem_intr_alloc(size, sleep ? KM_SLEEP : KM_NOSLEEP);
	if (p != NULL)
		NB_KMEM_COUNT(size);
	return p;
}

/*
 * Below freemin a thread that may sleep is about to wait for the page
 * daemon.  Get the reclaim thread going first: what it is waiting for may be
 * in our caches.  The number of free pages may be a tick old, and memory can
 * be gone before it says so.
 */
void *
os_alloc(size_t size, int flags)
{
	const bool sleep = (flags & OS_M_NOSLEEP) == 0;
	void *p;

	KASSERT(size != 0);
	if (sleep)
		NB_ASSERT_SLEEPABLE();
#ifdef XPORT_SELFTEST
	if (nb_st_alloc_fails())
		return NULL;
#endif
	if (__predict_false(uvm_availmem(true) < uvmexp.freemin))
		nb_reclaim_kick();
	p = nb_alloc(size, sleep);
	if (p == NULL) {
		nb_reclaim_kick();
		return NULL;
	}
	if (flags & OS_M_ZERO)
		memset(p, 0, size);
#ifdef XPORT_SELFTEST
	nb_st_alloc_count(size);
#endif
	return p;
}

void
os_free(void *p, size_t size)
{
	pool_cache_t pc = nb_cache_for(size);

#ifdef XPORT_SELFTEST
	nb_st_alloc_count(-(long)size);
#endif
	if (pc != NULL) {
		pool_cache_put(pc, p);
		return;
	}
	NB_KMEM_COUNT(-(long)size);
	kmem_intr_free(p, size);
}
