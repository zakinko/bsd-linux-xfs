/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_ASM_DIV64_H_
#define _PORT_ASM_DIV64_H_

#include <linux/math64.h>

/*
 * Divide the 64-bit variable n in place and return the remainder.
 */
#undef do_div
#define do_div(n, base) ({						\
	uint32_t xport_rem;						\
	_Static_assert(sizeof(n) == 8, "do_div wants a 64-bit variable"); \
	(n) = div_u64_rem((n), (base), &xport_rem);			\
	xport_rem;							\
})

#endif /* _PORT_ASM_DIV64_H_ */
