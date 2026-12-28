/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_BITOPS_H_
#define _PORT_LINUX_BITOPS_H_

#include <linux/types.h>

/*
 * Bit n of a map is bit n % BITS_PER_LONG of word n / BITS_PER_LONG,
 * whichever way the machine orders its bytes.
 *
 * The ones that return the old value order memory both ways; set_bit and
 * clear_bit are atomic and order nothing; those with two underscores are
 * neither.
 */
#define xport_bit_mask(n)	(1UL << ((unsigned long)(n) % BITS_PER_LONG))
#define xport_bit_word(n)	((unsigned long)(n) / BITS_PER_LONG)

#undef test_bit
#define test_bit(n, p)			xport_test_bit(n, p)
#undef set_bit
#define set_bit(n, p)			xport_set_bit(n, p)
#undef clear_bit
#define clear_bit(n, p)			xport_clear_bit(n, p)
#undef test_and_set_bit
#define test_and_set_bit(n, p)		xport_test_and_set_bit(n, p)
#undef test_and_clear_bit
#define test_and_clear_bit(n, p)	xport_test_and_clear_bit(n, p)
#undef __set_bit
#define __set_bit(n, p)			xport_set_bit_plain(n, p)
#undef __clear_bit
#define __clear_bit(n, p)		xport_clear_bit_plain(n, p)

static inline bool
xport_test_bit(unsigned long n, const volatile unsigned long *p)
{
	return (__atomic_load_n(&p[xport_bit_word(n)], __ATOMIC_RELAXED) &
	    xport_bit_mask(n)) != 0;
}

static inline void
xport_set_bit(unsigned long n, volatile unsigned long *p)
{
	(void)__atomic_fetch_or(&p[xport_bit_word(n)], xport_bit_mask(n),
	    __ATOMIC_RELAXED);
}

static inline void
xport_clear_bit(unsigned long n, volatile unsigned long *p)
{
	(void)__atomic_fetch_and(&p[xport_bit_word(n)], ~xport_bit_mask(n),
	    __ATOMIC_RELAXED);
}

/*
 * Linux promises a full barrier here, and a sequentially consistent
 * operation alone is not one on every machine; see compiler.h.
 */
static inline bool
xport_test_and_set_bit(unsigned long n, volatile unsigned long *p)
{
	unsigned long old;

	xport_full_barrier();
	old = __atomic_fetch_or(&p[xport_bit_word(n)], xport_bit_mask(n),
	    __ATOMIC_SEQ_CST);
	xport_full_barrier();
	return (old & xport_bit_mask(n)) != 0;
}

static inline bool
xport_test_and_clear_bit(unsigned long n, volatile unsigned long *p)
{
	unsigned long old;

	xport_full_barrier();
	old = __atomic_fetch_and(&p[xport_bit_word(n)], ~xport_bit_mask(n),
	    __ATOMIC_SEQ_CST);
	xport_full_barrier();
	return (old & xport_bit_mask(n)) != 0;
}

static inline void
xport_set_bit_plain(unsigned long n, unsigned long *p)
{
	p[xport_bit_word(n)] |= xport_bit_mask(n);
}

static inline void
xport_clear_bit_plain(unsigned long n, unsigned long *p)
{
	p[xport_bit_word(n)] &= ~xport_bit_mask(n);
}

/*
 * The number of the lowest (ffs) or highest (fls) bit set, counted from one,
 * and zero if there is none.
 */
#undef ffs
#define ffs(x)		__builtin_ffs((int)(x))
#undef fls
#define fls(x)		xport_fls64((unsigned int)(x))
#undef fls64
#define fls64(x)	xport_fls64(x)
static inline int
xport_fls64(uint64_t x)
{
	return x == 0 ? 0 : 64 - __builtin_clzll(x);
}

/* The number of the lowest bit that is clear, from zero.  There is one. */
#undef ffz
#define ffz(x)		__builtin_ctzl(~(unsigned long)(x))

#undef rol32
#define rol32(x, n)	xport_rol32(x, n)
static inline uint32_t
xport_rol32(uint32_t x, unsigned int n)
{
	return (x << (n & 31)) | (x >> (-n & 31));
}

/*
 * The number of bits set.  Not __builtin_popcount, which on many machines is
 * a call into the compiler's library.
 */
#undef hweight32
#define hweight32(x)	xport_hweight64((uint32_t)(x))
#undef hweight64
#define hweight64(x)	xport_hweight64(x)
static inline unsigned int
xport_hweight64(uint64_t x)
{
	x -= (x >> 1) & 0x5555555555555555ULL;
	x = (x & 0x3333333333333333ULL) + ((x >> 2) & 0x3333333333333333ULL);
	x = (x + (x >> 4)) & 0x0f0f0f0f0f0f0f0fULL;
	return (unsigned int)((x * 0x0101010101010101ULL) >> 56);
}

/*
 * The first bit from start on that is set (or clear) in a map of size bits,
 * or size.  flip is all ones to look for a clear bit.
 */
unsigned long xport_find_bit(const unsigned long *map, unsigned long size,
	    unsigned long start, unsigned long flip);

#undef find_next_bit
#define find_next_bit(m, size, start)	xport_find_bit(m, size, start, 0)
#undef find_next_zero_bit
#define find_next_zero_bit(m, size, start)				\
	xport_find_bit(m, size, start, ~0UL)
#undef find_first_zero_bit
#define find_first_zero_bit(m, size)	xport_find_bit(m, size, 0, ~0UL)

#undef for_each_set_bit
#define for_each_set_bit(bit, m, size)					\
	for ((bit) = find_next_bit(m, size, 0); (bit) < (size);		\
	    (bit) = find_next_bit(m, size, (unsigned long)(bit) + 1))

#endif /* _PORT_LINUX_BITOPS_H_ */
