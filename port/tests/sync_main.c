/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <stdlib.h>

#include "data.h"
#include "sync.h"
#include "sync_test.h"
#include <linux/printk.h>

/* port/bio.c has the real one, but there are no block devices here. */
const char *
xport_bdev_name(const struct block_device *b)
{

	(void)b;
	return "none";
}

struct job {
	os_thread_t	thread;
	void		(*fn)(unsigned int);
	unsigned int	number;
};

static void
job_main(void *arg)
{
	struct job *j = arg;

	j->fn(j->number);
}

void
run_threads(unsigned int n, void (*fn)(unsigned int))
{
	struct job jobs[64];
	unsigned int i;

	CHECK(n <= 64);
	for (i = 0; i < n; i++) {
		jobs[i].fn = fn;
		jobs[i].number = i;
		CHECK(os_thread_create(&jobs[i].thread, job_main, &jobs[i],
		    "test") == 0);
	}
	for (i = 0; i < n; i++)
		os_thread_join(&jobs[i].thread);
}

static const struct {
	const char	*name;
	void		(*fn)(void);
} tests[] = {
	{ "atomics",	test_atomics },
	{ "locks",	test_locks },
	{ "waits",	test_waits },
	{ "signals",	test_signals },
	{ "kthreads",	test_kthreads },
	{ "workqueues",	test_workqueues },
	{ "memory",	test_memory },
	{ "percpu",	test_percpu },
	{ "lists",	test_lists },
	{ "block",	test_block },
};

int
main(int argc, char **argv)
{
	unsigned int rounds = argc > 1 ? (unsigned int)atoi(argv[1]) : 1;
	uint64_t start;
	size_t i;

	xport_sync_init();
	xport_data_init();
	(void)setvbuf(stdout, NULL, _IOLBF, 0);
	while (rounds-- > 0) {
		for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
			start = os_uptime();
			tests[i].fn();
			(void)printf("ok %s (%u ms)\n", tests[i].name,
			    (unsigned int)((os_uptime() - start) / 1000000));
		}
	}
	return 0;
}
