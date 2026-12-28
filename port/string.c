/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/string.h>

void *
xport_memchr_inv(const void *data, int c, size_t len)
{
	const unsigned char *p = data;

	for (; len > 0; p++, len--)
		if (*p != (unsigned char)c)
			return (void *)(uintptr_t)p;
	return NULL;
}

void
xport_memtostr_pad(char *dst, size_t dsize, const char *src, size_t ssize)
{
	size_t n;

	for (n = 0; n < ssize && n < dsize - 1 && src[n] != '\0'; n++)
		dst[n] = src[n];
	memset(dst + n, 0, dsize - n);
}
