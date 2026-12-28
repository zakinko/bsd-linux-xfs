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
#include <sys/kmem.h>

#include "data.h"
#include "sync_test.h"

static volatile unsigned long nb_st_bytes;
static volatile unsigned int nb_st_failing;

struct st_job {
	os_thread_t	  thread;
	void		(*fn)(unsigned int);
	unsigned int	  number;
};

/* Called by os_alloc: whether this one is to fail. */
bool
nb_st_alloc_fails(void)
{

	if (__predict_true(atomic_load_relaxed(&nb_st_failing) == 0))
		return false;
	atomic_dec_uint(&nb_st_failing);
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

static const struct {
	const char	 *name;
	void		(*fn)(void);
} st_port_tests[] = {
	{ "atomics",	test_atomics },
	{ "locks",	test_locks },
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
		(*st_port_tests[i].fn)();
		printf("xfs selftest: port %s ok\n", st_port_tests[i].name);
	}
	xport_data_fini();
	os_rcu_barrier();
}
