/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_UUID_H_
#define _PORT_LINUX_UUID_H_

#include <linux/types.h>

/*
 * Sixteen bytes in the order they are written in, on disk as in memory.
 */
#define uuid_t		xport_uuid_t
#define uuid_copy	xport_uuid_copy
#define uuid_equal	xport_uuid_equal
#define uuid_is_null	xport_uuid_is_null

#undef UUID_SIZE
#define UUID_SIZE	16

typedef struct {
	__u8	b[UUID_SIZE];
} uuid_t;

static inline void
uuid_copy(uuid_t *dst, const uuid_t *src)
{
	memcpy(dst, src, sizeof(*dst));
}

static inline bool
uuid_equal(const uuid_t *a, const uuid_t *b)
{
	return memcmp(a, b, sizeof(*a)) == 0;
}

static inline bool
uuid_is_null(const uuid_t *u)
{
	static const uuid_t null;

	return uuid_equal(u, &null);
}

#endif /* _PORT_LINUX_UUID_H_ */
