/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LOG2_H_
#define _PORT_LINUX_LOG2_H_

#include <linux/types.h>

/*
 * The largest i with 1 << i no more than n, which must not be zero.
 */
#undef ilog2
#define ilog2(n)	(63 - __builtin_clzll((unsigned long long)(n)))

#undef is_power_of_2
#define is_power_of_2(n)	xport_is_power_of_2(n)
static inline bool
xport_is_power_of_2(unsigned long n)
{
	return n != 0 && (n & (n - 1)) == 0;
}

/* n must not be zero, nor so large that the answer does not fit. */
#undef rounddown_pow_of_two
#define rounddown_pow_of_two(n)	(1UL << ilog2((unsigned long)(n)))
#undef roundup_pow_of_two
#define roundup_pow_of_two(n)	xport_roundup_pow_of_two(n)
static inline unsigned long
xport_roundup_pow_of_two(unsigned long n)
{
	return n <= 1 ? 1 : 1UL << (ilog2(n - 1) + 1);
}

/* The largest power of two that divides n; zero for zero. */
#undef max_pow_of_two_factor
#define max_pow_of_two_factor(n) ({					\
	__auto_type xport_n = (n) + 0;					\
	xport_n & -xport_n;						\
})

#endif /* _PORT_LINUX_LOG2_H_ */
