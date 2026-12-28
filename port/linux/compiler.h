/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_COMPILER_H_
#define _PORT_LINUX_COMPILER_H_

/*
 * Annotations, and access to memory that others change at the same time.
 * This file includes nothing, so that any other may include it.
 */

#undef likely
#undef unlikely
#define likely(x)	__builtin_expect(!!(x), 1)
#define unlikely(x)	__builtin_expect(!!(x), 0)

#undef __packed
#undef __must_check
#undef __maybe_unused
#undef __printf
#undef __aligned
#define __packed		__attribute__((__packed__))
#define __must_check		__attribute__((__warn_unused_result__))
#define __maybe_unused		__attribute__((__unused__))
#define __printf(f, a)		__attribute__((__format__(__printf__, f, a)))
#define __aligned(n)		__attribute__((__aligned__(n)))
#define noinline		__attribute__((__noinline__))
#define fallthrough		__attribute__((__fallthrough__))

#ifdef __has_attribute
#if __has_attribute(__nonstring__)
#define __nonstring		__attribute__((__nonstring__))
#endif
#endif
#ifndef __nonstring
#define __nonstring
#endif

/* For a static checker that does not run here. */
#define __user
#define __percpu
#define __rcu
#define __force
#define __bitwise
#define __acquires(x)
#define __releases(x)
#define __acquire(x)		((void)0)
#define __release(x)		((void)0)
#define __must_hold(x)
#define __acquires_shared(x)
#define __releases_shared(x)
#define __must_hold_shared(x)
#undef __counted_by			/* macOS has one of its own */
#define __counted_by(x)
#define __counted_by_ptr(x)

/*
 * The size of a cache line is a guess, and being wrong costs time only.
 * The allocators in slab.h honour the alignment.
 */
#define XPORT_CACHE_LINE	64
#define ____cacheline_aligned		__aligned(XPORT_CACHE_LINE)
#define ____cacheline_aligned_in_smp	____cacheline_aligned

#if defined(__SANITIZE_THREAD__)
#define XPORT_TSAN	1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define XPORT_TSAN	1
#endif
#endif

#define barrier()	__asm__ __volatile__("" : : : "memory")

/* In a loop that waits for another CPU. */
#define cpu_relax()	os_yield()

#ifdef XPORT_TSAN

/*
 * ThreadSanitizer neither understands fences nor takes volatile for atomic.
 * An atomic operation on one variable that all share orders at least as much
 * as a fence, and it does understand that.
 */
extern unsigned int xport_fence;
#define smp_mb()	\
	((void)__atomic_fetch_add(&xport_fence, 0, __ATOMIC_SEQ_CST))
#define smp_rmb()	smp_mb()
#define smp_wmb()	smp_mb()

#define READ_ONCE(x)	__atomic_load_n(&(x), __ATOMIC_RELAXED)
#define WRITE_ONCE(x, v)	do {					\
	__atomic_store_n(&(x), v, __ATOMIC_RELAXED);			\
} while (0)

#else

#define smp_mb()	__atomic_thread_fence(__ATOMIC_SEQ_CST)
#define smp_rmb()	__atomic_thread_fence(__ATOMIC_ACQUIRE)
#define smp_wmb()	__atomic_thread_fence(__ATOMIC_RELEASE)

#define READ_ONCE(x)		(*(const volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v)	do {					\
	volatile __typeof__(x) *__wo_p = &(x);				\
									\
	*__wo_p = (v);							\
} while (0)

#endif

#define data_race(x)		READ_ONCE(x)

#define smp_load_acquire(p)	__atomic_load_n(p, __ATOMIC_ACQUIRE)
#define smp_store_release(p, v)	__atomic_store_n(p, v, __ATOMIC_RELEASE)

/*
 * An operation that both changes memory and returns a value is a full
 * barrier in XFS's eyes: nothing before it moves after it, nor the other way
 * round.  An x86 locked instruction is one.  Elsewhere __ATOMIC_SEQ_CST only
 * orders it with other such operations, and plain accesses may pass.
 */
#if defined(__x86_64__) || defined(__i386__) || defined(XPORT_TSAN)
#define xport_full_barrier()	barrier()
#else
#define xport_full_barrier()	smp_mb()
#endif

#define smp_mb__before_atomic()	smp_mb()
#define smp_mb__after_atomic()	smp_mb()

#define xchg(p, v)	__extension__ ({				\
	xport_full_barrier();						\
	__typeof__(*(p)) __xc_ret =					\
	    __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);		\
	xport_full_barrier();						\
	__xc_ret;							\
})

/* Returns what was there, which is "o" if the exchange was made. */
#define cmpxchg(p, o, n)	__extension__ ({			\
	__typeof__(*(p)) __cx_old = (o);				\
	xport_full_barrier();						\
	(void)__atomic_compare_exchange_n(p, &__cx_old, n, 0,		\
	    __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);			\
	xport_full_barrier();						\
	__cx_old;							\
})

#endif /* _PORT_LINUX_COMPILER_H_ */
