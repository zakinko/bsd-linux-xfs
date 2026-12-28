/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_ATOMIC_H_
#define _PORT_LINUX_ATOMIC_H_

#include <linux/types.h>
#include <linux/compiler.h>

/*
 * Counters that are changed without a lock.  The operations that return
 * nothing order nothing; those that return a value are full barriers.
 */
typedef struct {
	int	counter;
} atomic_t;

typedef struct {
	int64_t	counter __aligned(8);
} atomic64_t;

#define ATOMIC_INIT(i)		{ (i) }
#define ATOMIC64_INIT(i)	{ (i) }

static inline int
atomic_read(const atomic_t *v)
{
	return __atomic_load_n(&v->counter, __ATOMIC_RELAXED);
}

static inline void
atomic_set(atomic_t *v, int i)
{
	__atomic_store_n(&v->counter, i, __ATOMIC_RELAXED);
}

static inline void
atomic_add(int i, atomic_t *v)
{
	(void)__atomic_fetch_add(&v->counter, i, __ATOMIC_RELAXED);
}

static inline void
atomic_sub(int i, atomic_t *v)
{
	(void)__atomic_fetch_sub(&v->counter, i, __ATOMIC_RELAXED);
}

static inline int
atomic_add_return(int i, atomic_t *v)
{
	int r;

	xport_full_barrier();
	r = __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST);
	xport_full_barrier();
	return r;
}

#define atomic_inc(v)		atomic_add(1, v)
#define atomic_dec(v)		atomic_sub(1, v)
#define atomic_inc_return(v)	atomic_add_return(1, v)
#define atomic_dec_return(v)	atomic_add_return(-1, v)
#define atomic_dec_and_test(v)	(atomic_add_return(-1, v) == 0)

/*
 * Not every 32-bit machine can change 64 bits at once.  Then port/atomic64.c
 * does it with locks.
 */
#if __GCC_ATOMIC_LLONG_LOCK_FREE < 2 || defined(XPORT_TEST_ATOMIC64_LOCKS)
#define XPORT_ATOMIC64_LOCKS	1

int64_t	 xport_atomic64_read(const atomic64_t *);
void	 xport_atomic64_set(atomic64_t *, int64_t);
int64_t	 xport_atomic64_add(int64_t, atomic64_t *);

#else

static inline int64_t
xport_atomic64_read(const atomic64_t *v)
{
	return __atomic_load_n(&v->counter, __ATOMIC_RELAXED);
}

static inline void
xport_atomic64_set(atomic64_t *v, int64_t i)
{
	__atomic_store_n(&v->counter, i, __ATOMIC_RELAXED);
}

static inline int64_t
xport_atomic64_add(int64_t i, atomic64_t *v)
{
	return __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST);
}

#endif

#define atomic64_read(v)	xport_atomic64_read(v)
#define atomic64_set(v, i)	xport_atomic64_set(v, i)
#define atomic64_add(i, v)	((void)xport_atomic64_add(i, v))
#define atomic64_sub(i, v)	((void)xport_atomic64_add(-(int64_t)(i), v))

static inline int64_t
atomic64_add_return(int64_t i, atomic64_t *v)
{
	int64_t r;

	xport_full_barrier();
	r = xport_atomic64_add(i, v);
	xport_full_barrier();
	return r;
}

#define atomic64_inc(v)		atomic64_add(1, v)
#define atomic64_dec(v)		atomic64_sub(1, v)
#define atomic64_inc_return(v)	atomic64_add_return(1, v)
#define atomic64_dec_return(v)	atomic64_add_return(-1, v)
#define atomic64_dec_and_test(v)	(atomic64_add_return(-1, v) == 0)

/*
 * Exchange if the value is *old, or else store the value in *old.
 */
static inline bool
atomic_try_cmpxchg(atomic_t *v, int *old, int new)
{
	bool done;

	xport_full_barrier();
	done = __atomic_compare_exchange_n(&v->counter, old, new, false,
	    __ATOMIC_SEQ_CST, __ATOMIC_RELAXED);
	xport_full_barrier();
	return done;
}

/*
 * Add i unless the value is u.  Returns whether it did.
 */
static inline bool
atomic_add_unless(atomic_t *v, int i, int u)
{
	int old = atomic_read(v);

	do {
		if (old == u)
			return false;
	} while (!atomic_try_cmpxchg(v, &old, (int)((unsigned int)old + i)));
	return true;
}

#define atomic_inc_not_zero(v)	atomic_add_unless(v, 1, 0)

#endif /* _PORT_LINUX_ATOMIC_H_ */
