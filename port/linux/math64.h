/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_MATH64_H_
#define _PORT_LINUX_MATH64_H_

#include <linux/types.h>

/*
 * A 32-bit kernel may lack the compiler's helpers for dividing 64-bit
 * numbers, so nothing here lets the compiler call them.
 */
uint64_t xport_udiv64(uint64_t n, uint64_t d, uint64_t *rem);

static inline u64
div64_u64_rem(u64 n, u64 d, u64 *rem)
{
#if __SIZEOF_LONG__ == 8
	*rem = n % d;
	return n / d;
#else
	return xport_udiv64(n, d, rem);
#endif
}

static inline u64
div64_u64(u64 n, u64 d)
{
	u64 rem;

	return div64_u64_rem(n, d, &rem);
}

static inline u64
div_u64_rem(u64 n, u32 d, u32 *rem)
{
	u64 q, r;

	q = div64_u64_rem(n, d, &r);
	*rem = (u32)r;
	return q;
}

static inline u64
div_u64(u64 n, u32 d)
{
	u32 rem;

	return div_u64_rem(n, d, &rem);
}

/*
 * As in C, the quotient is rounded towards zero and the remainder has the
 * sign of n.
 */
static inline s64
div_s64_rem(s64 n, s32 d, s32 *rem)
{
	u64 un, q;
	u32 ud, r;

	un = n < 0 ? -(u64)n : (u64)n;
	ud = d < 0 ? -(u32)d : (u32)d;
	q = div_u64_rem(un, ud, &r);
	*rem = (s32)(n < 0 ? -r : r);
	return (s64)((n < 0) != (d < 0) ? -q : q);
}

static inline s64
div_s64(s64 n, s32 d)
{
	s32 rem;

	return div_s64_rem(n, d, &rem);
}

#endif /* _PORT_LINUX_MATH64_H_ */
