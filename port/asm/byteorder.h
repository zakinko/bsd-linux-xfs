/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_ASM_BYTEORDER_H_
#define _PORT_ASM_BYTEORDER_H_

#include <linux/types.h>

/*
 * XFS tests whether __BIG_ENDIAN is defined.  Some systems define both names
 * and compare a third with them, so take away the one that is not true.
 */
#undef __BIG_ENDIAN
#undef __LITTLE_ENDIAN
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define __BIG_ENDIAN	4321
#elif __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define __LITTLE_ENDIAN	1234
#else
#error "unknown byte order"
#endif

/*
 * All of these can stand in a constant expression.
 */
#ifdef __BIG_ENDIAN
#define xport_be(n, x)	((uint##n##_t)(x))
#define xport_le(n, x)	__builtin_bswap##n((uint##n##_t)(x))
#else
#define xport_be(n, x)	__builtin_bswap##n((uint##n##_t)(x))
#define xport_le(n, x)	((uint##n##_t)(x))
#endif

#undef cpu_to_be16
#define cpu_to_be16(x)	xport_be(16, x)
#undef be16_to_cpu
#define be16_to_cpu(x)	xport_be(16, x)
#undef cpu_to_be32
#define cpu_to_be32(x)	xport_be(32, x)
#undef be32_to_cpu
#define be32_to_cpu(x)	xport_be(32, x)
#undef cpu_to_be64
#define cpu_to_be64(x)	xport_be(64, x)
#undef be64_to_cpu
#define be64_to_cpu(x)	xport_be(64, x)
#undef cpu_to_le16
#define cpu_to_le16(x)	xport_le(16, x)
#undef le16_to_cpu
#define le16_to_cpu(x)	xport_le(16, x)
#undef cpu_to_le32
#define cpu_to_le32(x)	xport_le(32, x)
#undef le32_to_cpu
#define le32_to_cpu(x)	xport_le(32, x)
#undef cpu_to_le64
#define cpu_to_le64(x)	xport_le(64, x)
#undef le64_to_cpu
#define le64_to_cpu(x)	xport_le(64, x)

/*
 * Add to a number kept in big endian order.  Not atomic.
 */
static inline void
be16_add_cpu(__be16 *p, u16 v)
{
	*p = cpu_to_be16(be16_to_cpu(*p) + v);
}

static inline void
be32_add_cpu(__be32 *p, u32 v)
{
	*p = cpu_to_be32(be32_to_cpu(*p) + v);
}

static inline void
be64_add_cpu(__be64 *p, u64 v)
{
	*p = cpu_to_be64(be64_to_cpu(*p) + v);
}

#endif /* _PORT_ASM_BYTEORDER_H_ */
