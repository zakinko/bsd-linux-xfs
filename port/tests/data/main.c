/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/bug.h>
#include "data.h"
#include "test.h"

int test_rounds = 20000;

static void
run(const char *name, void (*test)(void))
{
	test();
	/* All of the memory has to come back but the pool of spare nodes. */
	xport_data_fini();
	os_rcu_barrier();
	if (test_allocated != 0) {
		fprintf(stderr, "%s: %ld not freed\n", name, test_allocated);
		exit(1);
	}
	printf("ok %s\n", name);
	fflush(stdout);
}

/* The argument is how much each thread does, for slow machines. */
int
main(int argc, char **argv)
{
	if (argc > 1)
		test_rounds = atoi(argv[1]);
	test_messages();	/* begins with what comes before the init */
	xport_data_init();
	run("messages", test_messages);
	run("text", test_text);
	run("arith", test_arith);
	run("bits", test_bits);
	run("lists", test_lists);
	run("sorts", test_sorts);
	run("rbtree", test_rbtree);
	run("trees", test_trees);
	run("xarray", test_xarray);
	run("rhashtable", test_rhashtable);
	run("threads", test_threads);
	return 0;
}
