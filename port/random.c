/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/random.h>

u32
xport_random_u32(void)
{
	u32 v;

	os_random(&v, sizeof(v));
	return v;
}

/*
 * The upper half of a 32 by 32 bit product is even over 0 to ceil - 1, once
 * the products are left out whose lower half is below 2^32 mod ceil.
 */
u32
xport_random_u32_below(u32 ceil)
{
	u64 product;
	u32 reject;

	if (ceil <= 1)
		return 0;
	reject = -ceil % ceil;
	do {
		product = (u64)xport_random_u32() * ceil;
	} while ((u32)product < reject);
	return (u32)(product >> 32);
}
