/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * CRC32c, eight bytes at a time.
 *
 * The polynomial is 0x1edc6f41 (RFC 3720, 12.1), used with the bits of each
 * byte turned round, which makes it 0x82f63b78.
 */

#include <linux/crc32c.h>
#include <linux/unaligned.h>

/*
 * table[k][b] is what byte b leaves behind when k zero bytes follow it.  That
 * is the exclusive or of what each of its bits leaves, so only the eight
 * powers of two need to be written down and the compiler does the rest.
 */
#define E(i, a, b, c, d, e, f, g, h)					\
	(((i) & 0x01 ? a : 0) ^ ((i) & 0x02 ? b : 0) ^			\
	 ((i) & 0x04 ? c : 0) ^ ((i) & 0x08 ? d : 0) ^			\
	 ((i) & 0x10 ? e : 0) ^ ((i) & 0x20 ? f : 0) ^			\
	 ((i) & 0x40 ? g : 0) ^ ((i) & 0x80 ? h : 0))
#define E4(i, ...)							\
	E(i, __VA_ARGS__), E((i) + 1, __VA_ARGS__),			\
	E((i) + 2, __VA_ARGS__), E((i) + 3, __VA_ARGS__)
#define E16(i, ...)							\
	E4(i, __VA_ARGS__), E4((i) + 4, __VA_ARGS__),			\
	E4((i) + 8, __VA_ARGS__), E4((i) + 12, __VA_ARGS__)
#define E64(i, ...)							\
	E16(i, __VA_ARGS__), E16((i) + 16, __VA_ARGS__),		\
	E16((i) + 32, __VA_ARGS__), E16((i) + 48, __VA_ARGS__)
#define TABLE(...)							\
	E64(0, __VA_ARGS__), E64(64, __VA_ARGS__),			\
	E64(128, __VA_ARGS__), E64(192, __VA_ARGS__)

static const u32 table[8][256] = {
	{ TABLE(0xf26b8303, 0xe13b70f7, 0xc79a971f, 0x8ad958cf,
	    0x105ec76f, 0x20bd8ede, 0x417b1dbc, 0x82f63b78) },
	{ TABLE(0x13a29877, 0x274530ee, 0x4e8a61dc, 0x9d14c3b8,
	    0x3fc5f181, 0x7f8be302, 0xff17c604, 0xfbc3faf9) },
	{ TABLE(0xa541927e, 0x4f6f520d, 0x9edea41a, 0x38513ec5,
	    0x70a27d8a, 0xe144fb14, 0xc76580d9, 0x8b277743) },
	{ TABLE(0xdd45aab8, 0xbf672381, 0x7b2231f3, 0xf64463e6,
	    0xe964b13d, 0xd725148b, 0xaba65fe7, 0x52a0c93f) },
	{ TABLE(0x38116fac, 0x7022df58, 0xe045beb0, 0xc5670b91,
	    0x8f2261d3, 0x1ba8b557, 0x37516aae, 0x6ea2d55c) },
	{ TABLE(0xef306b19, 0xdb8ca0c3, 0xb2f53777, 0x6006181f,
	    0xc00c303e, 0x85f4168d, 0x0e045beb, 0x1c08b7d6) },
	{ TABLE(0x68032cc8, 0xd0065990, 0xa5e0c5d1, 0x4e2dfd53,
	    0x9c5bfaa6, 0x3d5b83bd, 0x7ab7077a, 0xf56e0ef4) },
	{ TABLE(0x493c7d27, 0x9278fa4e, 0x211d826d, 0x423b04da,
	    0x847609b4, 0x0d006599, 0x1a00cb32, 0x34019664) },
};

static inline u32
crc_byte(u32 crc, unsigned char c)
{
	return (crc >> 8) ^ table[0][(crc ^ c) & 0xff];
}

static inline u32
crc_word(u32 crc, const unsigned char *p)
{
	u32 lo = get_unaligned_le32(p) ^ crc;
	u32 hi = get_unaligned_le32(p + 4);

	return table[7][lo & 0xff] ^ table[6][(lo >> 8) & 0xff] ^
	    table[5][(lo >> 16) & 0xff] ^ table[4][lo >> 24] ^
	    table[3][hi & 0xff] ^ table[2][(hi >> 8) & 0xff] ^
	    table[1][(hi >> 16) & 0xff] ^ table[0][hi >> 24];
}

u32
xport_crc32c_table(u32 crc, const void *data, size_t len)
{
	const unsigned char *p = data;

	for (; len >= 8; p += 8, len -= 8)
		crc = crc_word(crc, p);
	while (len-- > 0)
		crc = crc_byte(crc, *p++);
	return crc;
}

/*
 * A system that can have the machine do it says so with OS_HAS_CRC32C, and
 * supplies os_crc32c with the same meaning, for any context.
 */
u32
xport_crc32c(u32 crc, const void *data, size_t len)
{
#ifdef OS_HAS_CRC32C
	return os_crc32c(crc, data, len);
#else
	return xport_crc32c_table(crc, data, len);
#endif
}
