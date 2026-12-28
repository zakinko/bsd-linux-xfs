/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/math64.h>

/*
 * Divide with nothing wider than the machine's own division, for systems
 * without __udivdi3.  d must not be zero.
 */
uint64_t
xport_udiv64(uint64_t n, uint64_t d, uint64_t *rem)
{
	uint64_t q, r;
	uint32_t hi;
	int i;

	if ((n >> 32) == 0 && (d >> 32) == 0) {
		*rem = (uint32_t)n % (uint32_t)d;
		return (uint32_t)n / (uint32_t)d;
	}

	/* The upper half at once if possible, then bit by bit. */
	q = 0;
	r = n >> 32;
	if ((d >> 32) == 0) {
		hi = (uint32_t)r;
		q = hi / (uint32_t)d;
		r = hi % (uint32_t)d;
	}
	for (i = 31; i >= 0; i--) {
		/* r < d here; when d is large, r * 2 can lose its top bit. */
		bool carry = (r >> 63) != 0;

		r = (r << 1) | ((n >> i) & 1);
		q <<= 1;
		if (carry || r >= d) {
			r -= d;
			q |= 1;
		}
	}
	*rem = r;
	return q;
}
