/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The self-test tells the console what failed and goes on; the module does
 * not load if anything did.
 */

#ifndef _OS_NETBSD_SELFTEST_H_
#define _OS_NETBSD_SELFTEST_H_

extern volatile unsigned int nb_st_failures;

void	 nb_st_fail(const char *file, int line, const char *what);

#define ST_CHECK(e) do {						\
	if (__predict_false(!(e)))					\
		nb_st_fail(__FILE__, __LINE__, #e);			\
} while (0)

/* Wait up to ten seconds for something another thread does. */
#define ST_WAIT(e) do {							\
	unsigned int _i;						\
									\
	for (_i = 0; !(e) && _i < 1000; _i++)				\
		(void)kpause("xfsst", false, mstohz(10), NULL);		\
	ST_CHECK(e);							\
} while (0)

void	 nb_st_block(const char *device);
void	 nb_st_port(void);

#endif /* _OS_NETBSD_SELFTEST_H_ */
