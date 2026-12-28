/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_MINMAX_H_
#define _PORT_LINUX_MINMAX_H_

/*
 * Each argument is evaluated once.  The + 0 lets a bit field be an argument.
 *
 * Linux refuses to compile a comparison between a signed and an unsigned
 * type, so xfs/ has none that would come out wrong, and it is not checked
 * again here.
 */
#define xport_pick(a, op, b) ({						\
	__auto_type xport_a = (a) + 0;					\
	__auto_type xport_b = (b) + 0;					\
	xport_a op xport_b ? xport_a : xport_b;				\
})

#undef min
#define min(a, b)		xport_pick(a, <, b)
#undef max
#define max(a, b)		xport_pick(a, >, b)
#undef min3
#define min3(a, b, c)		min(min(a, b), c)
#undef max3
#define max3(a, b, c)		max(max(a, b), c)
#undef min_t
#define min_t(t, a, b)		((t)min((t)(a), (t)(b)))
#undef max_t
#define max_t(t, a, b)		((t)max((t)(a), (t)(b)))
#undef clamp
#define clamp(v, lo, hi)	min(max(v, lo), hi)
#undef clamp_t
#define clamp_t(t, v, lo, hi)	min_t(t, max_t(t, v, lo), hi)

/* The smaller of the two that are not zero. */
#undef min_not_zero
#define min_not_zero(a, b) ({						\
	__auto_type xport_na = (a) + 0;					\
	__auto_type xport_nb = (b) + 0;					\
	xport_na == 0 ? xport_nb :					\
	    (xport_nb == 0 ? xport_na : min(xport_na, xport_nb));	\
})

#undef swap
#define swap(a, b)							\
	do {								\
		__typeof__(a) xport_t = (a);				\
		(a) = (b);						\
		(b) = xport_t;						\
	} while (0)

#endif /* _PORT_LINUX_MINMAX_H_ */
