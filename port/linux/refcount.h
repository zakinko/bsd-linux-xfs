/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_REFCOUNT_H_
#define _PORT_LINUX_REFCOUNT_H_

#include <linux/atomic.h>

/*
 * A reference count that would rather leak the object than free it while it
 * is in use.  Once the count goes wrong it stays far below zero.
 */
typedef struct {
	atomic_t	refs;
} refcount_t;

#define refcount_bad	xport_refcount_bad
void	 refcount_bad(refcount_t *);

static inline void
refcount_set(refcount_t *r, int n)
{
	atomic_set(&r->refs, n);
}

static inline unsigned int
refcount_read(const refcount_t *r)
{
	return atomic_read(&r->refs);
}

static inline bool
refcount_inc_not_zero(refcount_t *r)
{
	int old = atomic_read(&r->refs);

	do {
		if (old == 0)
			return false;
		if (old < 0 || old == __INT_MAX__) {
			refcount_bad(r);
			return true;
		}
	} while (!atomic_try_cmpxchg(&r->refs, &old, old + 1));
	return true;
}

static inline void
refcount_inc(refcount_t *r)
{
	if (!refcount_inc_not_zero(r))
		refcount_bad(r);
}

static inline bool __must_check
refcount_dec_and_test(refcount_t *r)
{
	int n = atomic_dec_return(&r->refs);

	if (unlikely(n < 0))
		refcount_bad(r);
	return n == 0;
}

#endif /* _PORT_LINUX_REFCOUNT_H_ */
