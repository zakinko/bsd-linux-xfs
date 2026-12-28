/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_OVERFLOW_H_
#define _PORT_LINUX_OVERFLOW_H_

#include <linux/limits.h>
#include <linux/stddef.h>

/*
 * True if the result does not fit in *d, which gets it cut short.
 */
#undef check_add_overflow
#define check_add_overflow(a, b, d)	__builtin_add_overflow(a, b, d)
#undef check_mul_overflow
#define check_mul_overflow(a, b, d)	__builtin_mul_overflow(a, b, d)

/*
 * *d = a << s.  True, with *d zero, if s is out of range, a is negative, or
 * a bit is lost.
 */

/* Written so that the compiler has nothing to say about unsigned types. */
#define xport_neg(v)	((v) < 1 && (v) != 0)
#undef check_shl_overflow
#define check_shl_overflow(a, s, d) ({					\
	__auto_type xport_a = (a) + 0;					\
	__auto_type xport_s = (s) + 0;					\
	__typeof__(d) xport_d = (d);					\
	bool xport_bad = xport_neg(xport_a) || xport_neg(xport_s) || \
	    (unsigned int)xport_s >= sizeof(*xport_d) * 8;		\
	*xport_d = xport_bad ? 0 : (__typeof__(*xport_d))		\
	    ((uint64_t)xport_a << xport_s);				\
	if (!xport_bad && (xport_neg(*xport_d) ||				\
	    (uint64_t)*xport_d >> xport_s != (uint64_t)xport_a)) {	\
		*xport_d = 0;						\
		xport_bad = true;					\
	}								\
	xport_bad;							\
})

/*
 * Sizes to be allocated.  One that does not fit becomes SIZE_MAX, which no
 * allocation can satisfy.
 */
static inline size_t
xport_size_add_mul(size_t base, size_t n, size_t each)
{
	size_t size;

	if (__builtin_mul_overflow(n, each, &size) ||
	    __builtin_add_overflow(size, base, &size))
		return SIZE_MAX;
	return size;
}

/*
 * A structure with n of the array at its end.  A constant if n is one.
 */
#define xport_struct_size(base, each, n)				\
	__builtin_choose_expr(__builtin_constant_p(n),			\
	    (base) + (size_t)(n) * (each),				\
	    xport_size_add_mul((base), (n), (each)))
#undef struct_size
#define struct_size(p, member, n)					\
	xport_struct_size(sizeof(*(p)), sizeof((p)->member[0]), n)
#undef struct_size_t
#define struct_size_t(type, member, n)					\
	xport_struct_size(sizeof(type), sizeof(((type *)0)->member[0]), n)

#endif /* _PORT_LINUX_OVERFLOW_H_ */
