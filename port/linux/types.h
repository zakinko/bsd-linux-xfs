/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_TYPES_H_
#define _PORT_LINUX_TYPES_H_

#include "os.h"
#include <linux/compiler.h>

/*
 * Names that a system is likely to have for something else are taken over by
 * a macro, so the system's headers have to come first.  os.h above sees to
 * that.
 */

typedef uint8_t		u8;
typedef uint16_t	u16;
typedef uint32_t	u32;
typedef uint64_t	u64;
typedef int8_t		s8;
typedef int16_t		s16;
typedef int32_t		s32;
typedef int64_t		s64;

typedef uint8_t		__u8;
typedef uint16_t	__u16;
typedef uint32_t	__u32;
typedef uint64_t	__u64;
typedef int8_t		__s8;
typedef int16_t		__s16;
typedef int32_t		__s32;
typedef int64_t		__s64;

/* These say how the bytes lie, and are not checked by the compiler. */
typedef uint16_t	__le16;
typedef uint16_t	__be16;
typedef uint32_t	__le32;
typedef uint32_t	__be32;
typedef uint64_t	__le64;
typedef uint64_t	__be64;

#define uint		xport_uint_t
typedef unsigned int	xport_uint_t;

/* 12 bits of major and 20 of minor; see kdev_t.h. */
#define dev_t		xport_dev_t
typedef uint32_t	xport_dev_t;

#define loff_t		xport_loff_t
typedef int64_t		xport_loff_t;

typedef uint64_t	sector_t;	/* always 512 bytes */
typedef unsigned long	pgoff_t;
typedef unsigned short	umode_t;
typedef unsigned int	gfp_t;
typedef unsigned int	fmode_t;
typedef int64_t		time64_t;

#undef __aligned_u64
#define __aligned_u64	uint64_t __attribute__((__aligned__(8)))

struct list_head {
	struct list_head *next;
	struct list_head *prev;
};

struct hlist_node {
	struct hlist_node *next;
	struct hlist_node **pprev;
};

struct hlist_head {
	struct hlist_node *first;
};

#undef BITS_PER_BYTE
#define BITS_PER_BYTE		8
#undef BITS_PER_LONG
#define BITS_PER_LONG		(__SIZEOF_LONG__ * 8)
#undef BITS_TO_LONGS
#define BITS_TO_LONGS(n)	(((n) + BITS_PER_LONG - 1) / BITS_PER_LONG)
#undef DECLARE_BITMAP
#define DECLARE_BITMAP(name, n)	unsigned long name[BITS_TO_LONGS(n)]

#endif /* _PORT_LINUX_TYPES_H_ */
