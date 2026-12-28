/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_STRING_H_
#define _PORT_LINUX_STRING_H_

#include <linux/build_bug.h>
#include <linux/types.h>

/*
 * The first byte that is not c, or NULL if they all are.
 */
#define memchr_inv	xport_memchr_inv
void	*xport_memchr_inv(const void *p, int c, size_t len);

/*
 * Make a string of a fixed array that has a NUL only when there is room for
 * one, and clear the rest of dst.
 */
#undef memtostr_pad
#define memtostr_pad(dst, src)						\
	do {								\
		_Static_assert(sizeof(dst) > 1 && sizeof((dst)[0]) == 1 && \
		    sizeof((src)[0]) == 1, "memtostr_pad wants arrays");	\
		xport_memtostr_pad((dst), sizeof(dst), (src), sizeof(src)); \
	} while (0)
void	xport_memtostr_pad(char *dst, size_t dsize, const char *src,
	    size_t ssize);

#endif /* _PORT_LINUX_STRING_H_ */
