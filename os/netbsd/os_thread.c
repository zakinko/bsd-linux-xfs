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

/* A function in -current, where modules do not see struct uvm. */
#ifndef uvm_lwp_is_pagedaemon
#define uvm_lwp_is_pagedaemon(l)	((l) == uvm.pagedaemon_lwp)
#endif

struct nb_tls {
	struct os_tls	 tls;
	kauth_cred_t	 cred;		/* see nb_cred_enter() */
};

static specificdata_key_t nb_tls_key;

/*
 * The page daemon cannot wait for memory, so its words are here.
 */
static struct nb_tls nb_tls_pagedaemon;

static void
nb_tls_done(struct os_tls *tls)
{

	if (tls->wait != NULL)
		xport_thread_exit(tls);
}

static void
nb_tls_free(void *p)
{
	struct nb_tls *t = p;

	nb_tls_done(&t->tls);
	kmem_free(t, sizeof(*t));
}

int
nb_thread_init(void)
{

	memset(&nb_tls_pagedaemon, 0, sizeof(nb_tls_pagedaemon));
	return lwp_specific_key_create(&nb_tls_key, nb_tls_free);
}

/* Calls nb_tls_free for every thread that ever came by. */
void
nb_thread_fini(void)
{

	lwp_specific_key_delete(nb_tls_key);
	nb_tls_done(&nb_tls_pagedaemon.tls);
}

static struct nb_tls *
nb_tls_get(void)
{
	struct nb_tls *t;

	KASSERT(!cpu_intr_p());
	KASSERT(!cpu_softintr_p());

	t = lwp_getspecific(nb_tls_key);
	if (__predict_true(t != NULL))
		return t;
	if (nb_pagedaemon())
		return &nb_tls_pagedaemon;

	t = kmem_zalloc(sizeof(*t), KM_SLEEP);
	lwp_setspecific(nb_tls_key, t);
	return t;
}

struct os_tls *
os_thread_local(void)
{

	return &nb_tls_get()->tls;
}

kauth_cred_t *
nb_thread_cred(void)
{

	return &nb_tls_get()->cred;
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
nb_pagedaemon(void)
{

	return uvm_lwp_is_pagedaemon(curlwp);
}

bool
os_thread_is_reclaim(void)
{

	return nb_pagedaemon() || nb_reclaim_self();
}

/*
 * These also end every cv_wait_sig: another thread has called exit(2), or
 * dumps core.
 */
static bool
nb_must_exit(void)
{

	return (curlwp->l_flag & (LW_WEXIT | LW_WCORE)) != 0;
}

bool
os_signal_pending(void)
{

	if (nb_must_exit())
		return true;
	return (curlwp->l_flag & LW_PENDSIG) != 0 &&
	    sigispending(curlwp, 0) != 0;
}

static bool
nb_signal_stops(int signo)
{

	return signo == SIGSTOP || signo == SIGTSTP || signo == SIGTTIN ||
	    signo == SIGTTOU || signo == SIGCONT;
}

/*
 * sigispending leaves out what is blocked or ignored, also by default.  What
 * is left ends the process unless there is a handler.  As with sigispending
 * itself, a stale answer does no harm, so nothing is locked.
 */
bool
os_signal_fatal(void)
{
	const struct proc *p = curproc;
	int signo;

	if (nb_must_exit())
		return true;
	if ((curlwp->l_flag & LW_PENDSIG) == 0)
		return false;
	for (signo = 1; signo < NSIG; signo++) {
		if (!nb_signal_stops(signo) &&
		    !sigismember(&p->p_sigctx.ps_sigcatch, signo) &&
		    sigispending(curlwp, signo) != 0)
			return true;
	}
	return false;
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
