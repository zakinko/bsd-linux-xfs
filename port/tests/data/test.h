/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _TESTS_DATA_TEST_H_
#define _TESTS_DATA_TEST_H_

#include "os.h"

#define CHECK(c)							\
	do {								\
		if (!(c)) {						\
			fprintf(stderr, "%s:%d: %s\n", __FILE__,	\
			    __LINE__, #c);				\
			abort();					\
		}							\
	} while (0)

extern char	test_log[65536];	/* what was logged since the last */
extern int	test_log_level;		/* test_log_clear, and how */
void		test_log_clear(void);

extern bool	test_nosleep_fails;	/* let those allocations fail */
extern int	test_fail_in;		/* let the n-th from now fail */
extern long	test_allocated;		/* how many are not freed */
extern uint64_t	test_uptime;		/* if not 0 */

extern int	test_rounds;		/* how long the threads run */

uint64_t	test_rand(uint64_t *state);

void	test_arith(void);
void	test_bits(void);
void	test_text(void);
void	test_messages(void);
void	test_lists(void);
void	test_sorts(void);
void	test_rbtree(void);
void	test_trees(void);
void	test_xarray(void);
void	test_rhashtable(void);
void	test_threads(void);

#endif /* _TESTS_DATA_TEST_H_ */
