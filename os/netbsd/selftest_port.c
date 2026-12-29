/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Runs tests of port/tests in the kernel.  A check that fails there panics.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"
#include "selftest.h"

#include <sys/atomic.h>
#include <sys/cpu.h>
#include <sys/kmem.h>

#ifdef NB_DDB
#include <machine/db_machdep.h>
#include <ddb/db_interface.h>
#endif

#include "data.h"
#include "sync_test.h"

static volatile unsigned long nb_st_bytes;
static volatile unsigned int nb_st_failing;

struct st_job {
	os_thread_t	  thread;
	void		(*fn)(unsigned int);
	unsigned int	  number;
};

/*
 * Called by os_alloc: whether this one is to fail.  Several threads may come
 * for the last failure, and only one may have it.
 */
bool
nb_st_alloc_fails(void)
{
	unsigned int n;

	do {
		n = atomic_load_relaxed(&nb_st_failing);
		if (__predict_true(n == 0))
			return false;
	} while (atomic_cas_uint(&nb_st_failing, n, n - 1) != n);
	return true;
}

void
nb_st_alloc_count(long bytes)
{

	atomic_add_long(&nb_st_bytes, bytes);
}

void
os_user_fail_allocs(unsigned int n)
{

	atomic_store_relaxed(&nb_st_failing, n);
}

size_t
os_user_allocated(void)
{

	return atomic_load_relaxed(&nb_st_bytes);
}

unsigned long
os_user_reclaim(unsigned long want)
{

	return nb_reclaim_ask(want);
}

static void
st_job_main(void *arg)
{
	struct st_job *j = arg;

	(*j->fn)(j->number);
}

void
run_threads(unsigned int n, void (*fn)(unsigned int))
{
	struct st_job *jobs;
	unsigned int i;

	jobs = kmem_zalloc(n * sizeof(*jobs), KM_SLEEP);
	for (i = 0; i < n; i++) {
		jobs[i].fn = fn;
		jobs[i].number = i;
		CHECK(os_thread_create(&jobs[i].thread, st_job_main, &jobs[i],
		    "xfsst") == 0);
	}
	for (i = 0; i < n; i++)
		os_thread_join(&jobs[i].thread);
	kmem_free(jobs, n * sizeof(*jobs));
}

/*
 * Someone who tells what our threads are doing when a test takes much longer
 * than it should.
 */
#define ST_PATIENCE	20	/* seconds */

static struct {
	kmutex_t	  lock;
	kcondvar_t	  cv;
	bool		  over;
	os_thread_t	  thread;
} st_watch;

static void
st_show_threads(void)
{
	struct lwp *l;

	printf("xfs selftest: this takes long; the threads are\n");
	mutex_enter(proc0.p_lock);
	LIST_FOREACH(l, &proc0.p_lwps, l_sibling) {
		if (l == curlwp || l->l_name == NULL ||
		    (strncmp(l->l_name, "xfs", 3) != 0 &&
		    strncmp(l->l_name, "test/", 5) != 0))
			continue;
		printf("%s: state %d wchan %p cpu %u\n", l->l_name, l->l_stat,
		    l->l_wchan, cpu_index(l->l_cpu));
#ifdef NB_DDB
		db_stack_trace_print((db_expr_t)(intptr_t)l, true, 12, "a",
		    printf);
#endif
	}
	mutex_exit(proc0.p_lock);
}

static void
st_watch_main(void *arg)
{

	mutex_enter(&st_watch.lock);
	while (!st_watch.over) {
		if (cv_timedwait(&st_watch.cv, &st_watch.lock,
		    mstohz(ST_PATIENCE * 1000)) != 0)
			st_show_threads();
	}
	mutex_exit(&st_watch.lock);
}

static void
st_watch_begin(void)
{

	mutex_init(&st_watch.lock, MUTEX_DEFAULT, IPL_NONE);
	cv_init(&st_watch.cv, "xfswatch");
	st_watch.over = false;
	CHECK(os_thread_create(&st_watch.thread, st_watch_main, NULL,
	    "xfswatch") == 0);
}

static void
st_watch_end(void)
{

	mutex_enter(&st_watch.lock);
	st_watch.over = true;
	cv_signal(&st_watch.cv);
	mutex_exit(&st_watch.lock);
	os_thread_join(&st_watch.thread);
	cv_destroy(&st_watch.cv);
	mutex_destroy(&st_watch.lock);
}

static const struct {
	const char	 *name;
	void		(*fn)(void);
} st_port_tests[] = {
	{ "atomics",	test_atomics },
	{ "locks",	test_locks },
	{ "waits",	test_waits },
	{ "kthreads",	test_kthreads },
	{ "workqueues",	test_workqueues },
	{ "memory",	test_memory },
	{ "percpu",	test_percpu },
	{ "lists",	test_lists },
};

void
nb_st_port(void)
{
	unsigned int i;

	xport_data_init();
	for (i = 0; i < __arraycount(st_port_tests); i++) {
		st_watch_begin();
		(*st_port_tests[i].fn)();
		st_watch_end();
		printf("xfs selftest: port %s ok\n", st_port_tests[i].name);
	}
	xport_data_fini();
	os_rcu_barrier();
}
