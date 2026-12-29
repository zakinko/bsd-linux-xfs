/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * A check that fails ends the program: what comes after would only confuse.
 */

#ifndef _PORT_TESTS_SYNC_TEST_H_
#define _PORT_TESTS_SYNC_TEST_H_

#include "os.h"
#include "os_user.h"

#define NTHREADS	8

#define CHECK(x)	do {						\
	if (!(x))							\
		os_panic("%s:%d: %s", __FILE__, __LINE__, #x);		\
} while (0)

/* Run fn in n threads, each with its number, and wait for them all. */
void	 run_threads(unsigned int n, void (*fn)(unsigned int));

void	 test_atomics(void);
void	 test_locks(void);
void	 test_waits(void);
void	 test_signals(void);
void	 test_kthreads(void);
void	 test_workqueues(void);
void	 test_memory(void);
void	 test_percpu(void);
void	 test_lists(void);
void	 test_block(void);

#endif /* _PORT_TESTS_SYNC_TEST_H_ */
