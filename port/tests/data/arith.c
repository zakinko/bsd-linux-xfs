/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <asm/div64.h>
#include <asm/page.h>
#include <linux/crc32c.h>
#include <linux/err.h>
#include <linux/kdev_t.h>
#include <linux/kernel.h>
#include <linux/math64.h>
#include <linux/overflow.h>
#include <linux/random.h>
#include <linux/unaligned.h>
#include "test.h"

/* These have to be constants. */
static const __be32 be_const = cpu_to_be32(0x01020304);
static_assert(ALIGN(5, 4) == 8);
static_assert(ALIGN(0x100000001ULL, 8U) == 0x100000008ULL, "wide");
static_assert(DIV_ROUND_UP(9, 4) == 3);
static_assert(IS_ENABLED(CONFIG_NOT_THERE) == 0);
#define CONFIG_THERE 1
static_assert(IS_ENABLED(CONFIG_THERE) == 1);
#if !IS_ENABLED(CONFIG_THERE) || IS_ENABLED(CONFIG_NOT_THERE)
#error "IS_ENABLED does not work in #if"
#endif

struct tail {
	uint64_t	a;
	uint32_t	b[];
};
static_assert(struct_size_t(struct tail, b, 3) == 24 - 4);

static uint64_t rnd = 1;

/* Random, with small and large ones alike. */
static uint64_t
any64(void)
{
	return test_rand(&rnd) >> (test_rand(&rnd) >> 58);
}

static void
test_endian(void)
{
	unsigned char b[9];
	const unsigned char *p = (const unsigned char *)&be_const;
	__be16 b16 = cpu_to_be16(0xffff);
	__be32 b32 = cpu_to_be32(0x00ffffff);
	__be64 b64 = cpu_to_be64(0xffffffffULL);
	__le32 l32 = cpu_to_le32(0x01020304);

	CHECK(p[0] == 1 && p[1] == 2 && p[2] == 3 && p[3] == 4);
	p = (const unsigned char *)&l32;
	CHECK(p[0] == 4 && p[1] == 3 && p[2] == 2 && p[3] == 1);
	CHECK(le32_to_cpu(l32) == 0x01020304);
	be16_add_cpu(&b16, 2);
	be32_add_cpu(&b32, 1);
	be64_add_cpu(&b64, -1);
	CHECK(be16_to_cpu(b16) == 1);
	CHECK(be32_to_cpu(b32) == 0x01000000);
	CHECK(be64_to_cpu(b64) == 0xfffffffeULL);

	put_unaligned_be64(0x0102030405060708ULL, b + 1);
	CHECK(b[1] == 1 && b[8] == 8);
	CHECK(get_unaligned_be64(b + 1) == 0x0102030405060708ULL);
	CHECK(get_unaligned_be32(b + 3) == 0x03040506);
	CHECK(get_unaligned_be16(b + 7) == 0x0708);
	put_unaligned_be32(0xa1a2a3a4, b + 1);
	put_unaligned_be16(0xb1b2, b + 5);
	CHECK(b[1] == 0xa1 && b[4] == 0xa4 && b[5] == 0xb1 && b[6] == 0xb2);
#if defined(__BIG_ENDIAN) == defined(__LITTLE_ENDIAN)
#error "one of the two has to be defined"
#endif
}

static void
test_division(void)
{
	u64 n, d, q, r, v;
	s32 sr, sd;
	u32 rem;
	int i;

	for (i = 0; i < 200000; i++) {
		n = any64();
		d = any64();
		if (d == 0)
			d = 1;
		q = xport_udiv64(n, d, &r);
		CHECK(q == n / d && r == n % d);
		CHECK(div64_u64(n, d) == n / d);
		d = (u32)d != 0 ? (u32)d : 7;
		v = n;
		rem = do_div(v, (u32)d);
		CHECK(v == n / d && rem == n % d);

		sd = (s32)any64();
		if (sd == 0 || sd == -1)
			sd = -3;
		CHECK(div_s64_rem((s64)n, sd, &sr) == (s64)n / sd);
		CHECK(sr == (s64)n % sd);
	}
	CHECK(xport_udiv64(U64_MAX, U64_MAX, &r) == 1 && r == 0);
	CHECK(xport_udiv64(U64_MAX, 1ULL << 63, &r) == 1);
	CHECK(div_s64(S64_MIN, 1) == S64_MIN);
}

static void
test_rounding(void)
{
	uint64_t x = 0x1234567890ULL;
	int i = -5, n = 0;
	struct { unsigned int f : 5; } bf = { 17 };

	CHECK(round_down(x, 4096U) == (x & ~0xfffULL));
	CHECK(round_up(x, 4096U) == ((x + 0xfff) & ~0xfffULL));
	CHECK(round_up(x & ~0xfffULL, 4096) == (x & ~0xfffULL));
	CHECK(roundup(10, 3) == 12 && roundup(12, 3) == 12);
	CHECK(rounddown(10, 3) == 9);
	CHECK(IS_ALIGNED(x, 16) && !IS_ALIGNED(x, 32));
	CHECK(ALIGN_DOWN(x, 32U) == x - 16);
	CHECK(min(n++, 5) == 0 && n == 1);	/* evaluated once */
	CHECK(max(bf.f, 3U) == 17);
	CHECK(min3(3, 1, 2) == 1 && max3(3, 1, 2) == 3);
	CHECK(clamp(7, 1, 5) == 5 && clamp(0, 1, 5) == 1);
	CHECK(min_t(unsigned int, -1, 5) == 5);
	CHECK(clamp_t(int64_t, -3, -2, 9) == -2);
	CHECK(min_not_zero(0U, 4U) == 4 && min_not_zero(4U, 0U) == 4);
	CHECK(min_not_zero(3U, 4U) == 3);
	CHECK(abs(i) == 5 && abs_diff(3U, 5U) == 2 && abs_diff(5U, 3U) == 2);
	CHECK(cmp_int(U64_MAX, 1ULL) == 1 && cmp_int(1, 2) == -1);
	CHECK(cmp_int(4, 4) == 0);
	i = 1;
	n = 2;
	swap(i, n);
	CHECK(i == 2 && n == 1);
	CHECK(PAGE_SIZE == 4096 && PAGE_MASK == ~4095UL);
	CHECK(upper_32_bits(0x100000002ULL) == 1);
	CHECK(lower_32_bits(0x100000002ULL) == 2);
	CHECK(S32_MIN < 0 && S64_MIN < 0 && S32_MAX > 0 && LLONG_MIN < 0);
}

static void
test_overflows(void)
{
	struct tail *t = NULL;
	volatile size_t many = SIZE_MAX / 4;
	uint32_t u;
	int32_t s;
	int64_t l;

	CHECK(check_add_overflow(0xffffffffU, 1U, &u) && u == 0);
	CHECK(!check_add_overflow(0xfffffffeU, 1U, &u) && u == 0xffffffffU);
	CHECK(check_add_overflow(INT64_MAX, (int64_t)1, &l));
	CHECK(check_mul_overflow(0x10000U, 0x10000U, &u));
	CHECK(!check_shl_overflow(1U, 31, &u) && u == 0x80000000U);
	CHECK(check_shl_overflow(1U, 32, &u) && u == 0);
	CHECK(check_shl_overflow(3U, 31, &u));
	CHECK(check_shl_overflow(1U, -1, &u));
	CHECK(check_shl_overflow(-1, 1, &s));
	CHECK(check_shl_overflow(1, 31, &s) && s == 0);
	CHECK(!check_shl_overflow(1, 30, &s) && s == 1 << 30);
	CHECK(check_shl_overflow(1ULL << 40, 24, &l) && l == 0);
	CHECK(!check_shl_overflow(1ULL << 40, 22, &l) && l == 1LL << 62);
	CHECK(struct_size(t, b, 2) == 16);
	CHECK(struct_size(t, b, many) == SIZE_MAX);
}

static void
test_log2s(void)
{
	unsigned long n, p;
	int i;

	CHECK(ilog2(1) == 0 && ilog2(1ULL << 63) == 63 && ilog2(1023) == 9);
	CHECK(!is_power_of_2(0) && is_power_of_2(1) && !is_power_of_2(6));
	CHECK(roundup_pow_of_two(0x1fffff) == 0x200000);
	for (i = 0; i < 10000; i++) {
		n = (test_rand(&rnd) & 0xffffff) + 1;
		for (p = 1; p < n; p *= 2)
			;
		CHECK(roundup_pow_of_two(n) == p);
		CHECK(rounddown_pow_of_two(n) == (p == n ? p : p / 2));
		CHECK(is_power_of_2(n) == (p == n));
	}
	CHECK(max_pow_of_two_factor(48U) == 16);
	CHECK(max_pow_of_two_factor(0U) == 0);
	CHECK(max_pow_of_two_factor(7U) == 1);
}

/* One bit at a time, straight from the definition. */
static u32
slow_crc(u32 crc, const unsigned char *p, size_t len)
{
	int i;

	while (len-- > 0) {
		crc ^= *p++;
		for (i = 0; i < 8; i++)
			crc = (crc >> 1) ^ (crc & 1 ? 0x82f63b78 : 0);
	}
	return crc;
}

static u32
whole_crc(const void *p, size_t len)
{
	return ~crc32c(~0U, p, len);
}

/* RFC 3720, B.4, and the usual check value. */
static void
test_crc_known(void)
{
	unsigned char b[32];
	int i;

	CHECK(whole_crc("123456789", 9) == 0xe3069283);
	memset(b, 0, sizeof(b));
	CHECK(whole_crc(b, sizeof(b)) == 0x8a9136aa);
	memset(b, 0xff, sizeof(b));
	CHECK(whole_crc(b, sizeof(b)) == 0x62a8ab43);
	for (i = 0; i < 32; i++)
		b[i] = (unsigned char)i;
	CHECK(whole_crc(b, sizeof(b)) == 0x46dd794e);
	for (i = 0; i < 32; i++)
		b[i] = (unsigned char)(31 - i);
	CHECK(whole_crc(b, sizeof(b)) == 0x113fdb5c);
}

static void
test_crc(void)
{
	static unsigned char b[4096 + 16];
	size_t off, len, cut;
	u32 want;
	int i;

	for (i = 0; i < (int)sizeof(b); i++)
		b[i] = (unsigned char)test_rand(&rnd);
	for (off = 0; off < 9; off++)
		for (len = 0; len < 80; len++)
			CHECK(xport_crc32c_table(~0U, b + off, len) ==
			    slow_crc(~0U, b + off, len));
	for (i = 0; i < 300; i++) {
		off = test_rand(&rnd) % 16;
		len = test_rand(&rnd) % 4096;
		cut = len > 0 ? test_rand(&rnd) % len : 0;
		want = slow_crc((u32)i, b + off, len);
		CHECK(crc32c((u32)i, b + off, len) == want);
		/* In two pieces it is the same. */
		CHECK(crc32c(crc32c((u32)i, b + off, cut), b + off + cut,
		    len - cut) == want);
	}
}

static void
test_misc(void)
{
	unsigned int seen[7] = { 0 }, v;
	int i;

	CHECK(MAJOR(MKDEV(8, 17)) == 8 && MINOR(MKDEV(8, 17)) == 17);
	CHECK(new_encode_dev(MKDEV(8, 17)) == 0x811);
	CHECK(new_encode_dev(MKDEV(0x123, 0x45678)) == 0x45612378);
	CHECK(new_decode_dev(0x45612378) == MKDEV(0x123, 0x45678));
	CHECK(sysv_encode_dev(MKDEV(8, 17)) == ((8 << 18) | 17));
	CHECK(sysv_major((8 << 18) | 17) == 8);
	CHECK(sysv_minor((8 << 18) | 17) == 17);
	CHECK(sysv_valid_dev(MKDEV(1, 0x3ffff)));
	CHECK(!sysv_valid_dev(MKDEV(1, 0x40000)));

	CHECK(IS_ERR(ERR_PTR(-5)) && PTR_ERR(ERR_PTR(-5)) == -5);
	CHECK(IS_ERR(ERR_PTR(-MAX_ERRNO)) && !IS_ERR(ERR_PTR(-MAX_ERRNO - 1)));
	CHECK(!IS_ERR(NULL) && !IS_ERR(&i));
	CHECK(PTR_ERR(ERR_CAST(ERR_PTR(-EFSCORRUPTED))) == -EFSCORRUPTED);
	CHECK(EFSCORRUPTED != EFSBADCRC);
	CHECK(xport_errno_out(-EFSCORRUPTED) == EIO);
	CHECK(xport_errno_out(-ENOSPC) == ENOSPC && xport_errno_out(0) == 0);

	for (i = 0; i < 7000; i++) {
		v = get_random_u32_below(7);
		CHECK(v < 7);
		seen[v]++;
	}
	for (i = 0; i < 7; i++)
		CHECK(seen[i] > 800 && seen[i] < 1200);
	CHECK(get_random_u32_below(1) == 0);
}

void
test_arith(void)
{
	test_endian();
	test_division();
	test_rounding();
	test_overflows();
	test_log2s();
	test_crc_known();
	test_crc();
	test_misc();
}
