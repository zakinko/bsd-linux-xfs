/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/bitops.h>

unsigned long
xport_find_bit(const unsigned long *map, unsigned long size,
    unsigned long start, unsigned long flip)
{
	unsigned long bit, word, n;

	if (start >= size)
		return size;
	n = xport_bit_word(start);
	word = __atomic_load_n(&map[n], __ATOMIC_RELAXED) ^ flip;
	word &= ~0UL << (start % BITS_PER_LONG);
	while (word == 0) {
		if (++n > xport_bit_word(size - 1))
			return size;
		word = __atomic_load_n(&map[n], __ATOMIC_RELAXED) ^ flip;
	}
	bit = n * BITS_PER_LONG + (unsigned long)__builtin_ctzl(word);
	return bit < size ? bit : size;
}
