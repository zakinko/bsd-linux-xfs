/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_MATH_H_
#define _PORT_LINUX_MATH_H_

#include <linux/types.h>

/* y is a power of two for these two. */
#undef round_down
#define round_down(x, y)	((x) & ~((__typeof__(x))(y) - 1))
#undef round_up
#define round_up(x, y)		((((x) - 1) | ((__typeof__(x))(y) - 1)) + 1)

#undef DIV_ROUND_UP
#define DIV_ROUND_UP(n, d)	(((n) + (d) - 1) / (d))

/* y is anything but zero for these two. */
#undef roundup
#define roundup(x, y) ({						\
	__typeof__(y) xport_y = (y);					\
	(((x) + (xport_y - 1)) / xport_y) * xport_y;			\
})
#undef rounddown
#define rounddown(x, y) ({						\
	__typeof__(x) xport_x = (x);					\
	xport_x - (xport_x % (y));					\
})

#undef abs
#define abs(x) ({							\
	__auto_type xport_v = (x) + 0;					\
	xport_v < 1 ? -xport_v : xport_v;				\
})

/* Right for unsigned types too, where a - b would wrap. */
#undef abs_diff
#define abs_diff(a, b) ({						\
	__auto_type xport_a = (a) + 0;					\
	__auto_type xport_b = (b) + 0;					\
	xport_a > xport_b ? xport_a - xport_b : xport_b - xport_a;	\
})

/* -1, 0 or 1, without the overflow that a - b can have. */
#undef cmp_int
#define cmp_int(a, b) ({						\
	__auto_type xport_a = (a) + 0;					\
	__auto_type xport_b = (b) + 0;					\
	(xport_a > xport_b) - (xport_a < xport_b);			\
})

#endif /* _PORT_LINUX_MATH_H_ */
