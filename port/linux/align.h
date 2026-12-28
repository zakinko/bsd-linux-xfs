/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_ALIGN_H_
#define _PORT_LINUX_ALIGN_H_

/*
 * To a multiple of a, which must be a power of two.  The mask is given the
 * type of x first: were it left as a 32-bit unsigned, it would clear the
 * upper half of a 64-bit x.
 */
#undef ALIGN_DOWN
#define ALIGN_DOWN(x, a)	((x) & ~((__typeof__(x))(a) - 1))
#undef ALIGN
#define ALIGN(x, a)							\
	(((x) + ((__typeof__(x))(a) - 1)) & ~((__typeof__(x))(a) - 1))
#undef IS_ALIGNED
#define IS_ALIGNED(x, a)	(((x) & ((__typeof__(x))(a) - 1)) == 0)

#endif /* _PORT_LINUX_ALIGN_H_ */
