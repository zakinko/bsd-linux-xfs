/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Threads, and the few words that belong to each.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/cpu.h>
#include <sys/kmem.h>
#include <sys/kthread.h>
#include <sys/sched.h>
#include <sys/signalvar.h>
#include <sys/specificdata.h>

#include <uvm/uvm.h>

static specificdata_key_t nb_tls_key;

static void
nb_tls_free(void *p)
{

	kmem_free(p, sizeof(struct os_tls));
}

/*
 * The page daemon cannot wait for memory, so it gets its words here and not
 * at the first use.
 */
int
nb_thread_init(void)
{
	int error;

	error = lwp_specific_key_create(&nb_tls_key, nb_tls_free);
	if (error)
		return error;
	lwp_setspecific_by_lwp(uvm.pagedaemon_lwp, nb_tls_key,
	    kmem_zalloc(sizeof(struct os_tls), KM_SLEEP));
	return 0;
}

/* Calls nb_tls_free for every thread that ever came by. */
void
nb_thread_fini(void)
{

	lwp_specific_key_delete(nb_tls_key);
}

struct os_tls *
os_thread_local(void)
{
	struct os_tls *tls;

	KASSERT(!cpu_intr_p());
	KASSERT(!cpu_softintr_p());

	tls = lwp_getspecific(nb_tls_key);
	if (__predict_true(tls != NULL))
		return tls;

	tls = kmem_zalloc(sizeof(*tls), KM_SLEEP);
	lwp_setspecific(nb_tls_key, tls);
	return tls;
}

static void
nb_thread_main(void *arg)
{
	os_thread_t *t = arg;

	/* The thread may look at this before kthread_create returns. */
	t->nb_lwp = curlwp;
	(*t->nb_fn)(t->nb_arg);
	kthread_exit(0);
}

int
os_thread_create(os_thread_t *t, void (*fn)(void *), void *arg,
    const char *name)
{
	struct lwp *l;
	int error;

	t->nb_fn = fn;
	t->nb_arg = arg;
	error = kthread_create(PRI_NONE, KTHREAD_MPSAFE | KTHREAD_MUSTJOIN,
	    NULL, nb_thread_main, t, &l, "%s", name);
	if (error)
		return error;
	t->nb_lwp = l;
	return 0;
}

void
os_thread_join(os_thread_t *t)
{

	kthread_join(t->nb_lwp);
	t->nb_lwp = NULL;
}

const void *
os_thread_self(void)
{

	return curlwp;
}

bool
os_thread_is_reclaim(void)
{

	return curlwp == uvm.pagedaemon_lwp || nb_reclaim_self();
}

bool
os_signal_pending(void)
{

	return (curlwp->l_flag & LW_PENDSIG) != 0 &&
	    sigispending(curlwp, 0) != 0;
}

void
os_yield(void)
{

	NB_ASSERT_SLEEPABLE();
	yield();
}

unsigned int
os_ncpu(void)
{

	return ncpu;
}

unsigned int
os_cpu(void)
{

	return cpu_index(curcpu());
}
