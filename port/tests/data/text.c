/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/bug.h>
#include <linux/cleanup.h>
#include <linux/kernel.h>
#include <linux/ratelimit.h>
#include <linux/string.h>
#include <linux/unaligned.h>
#include <linux/uuid.h>
#include "test.h"

const char *
xport_bdev_name(const struct block_device *b)
{
	return (const char *)b;
}

/* The name in parentheses is the C library's function, not our macro. */
#define SAME(...)							\
	do {								\
		char a[200], b[200];					\
		int na = snprintf(a, sizeof(a), __VA_ARGS__);		\
		int nb = (snprintf)(b, sizeof(b), __VA_ARGS__);		\
		if (na != nb || strcmp(a, b) != 0) {			\
			fprintf(stderr, "%s:%d: [%s] not [%s]\n",	\
			    __FILE__, __LINE__, a, b);			\
			abort();					\
		}							\
	} while (0)

#define GIVES(want, ...)						\
	do {								\
		char a[200];						\
		snprintf(a, sizeof(a), __VA_ARGS__);			\
		if (strcmp(a, want) != 0) {				\
			fprintf(stderr, "%s:%d: [%s] not [%s]\n",	\
			    __FILE__, __LINE__, a, want);		\
			abort();					\
		}							\
	} while (0)

/* The library is the reference for all that is standard. */
#define ONE_NUMBER(flags)						\
	do {								\
		SAME("%" flags "d|%" flags "i", i, i);			\
		SAME("%" flags "u", (unsigned int)i);			\
		SAME("%" flags "x|%" flags "X", (unsigned int)i,	\
		    (unsigned int)i);					\
		SAME("%" flags "o", (unsigned int)i);			\
		SAME("%" flags "lld|%" flags "llx", ll, ll);		\
		SAME("%" flags "ld|%" flags "lu", l, l);		\
	} while (0)

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat"
static void
test_numbers(void)
{
	static const long long some[] = { 0, 1, -1, 7, 8, 9, 10, -10, 255,
	    65536, INT_MAX, INT_MIN, LLONG_MAX, LLONG_MIN, 123456789012LL };
	unsigned int k;
	long long ll;
	long l;
	int i;

	for (k = 0; k < ARRAY_SIZE(some); k++) {
		ll = some[k];
		l = (long)ll;
		i = (int)ll;
		ONE_NUMBER("");
		ONE_NUMBER("5");
		ONE_NUMBER("-5");
		ONE_NUMBER("05");
		ONE_NUMBER("30");
		ONE_NUMBER("030");
		ONE_NUMBER("-30");
		ONE_NUMBER(".0");
		ONE_NUMBER(".5");
		ONE_NUMBER("12.5");
		ONE_NUMBER("-12.5");
		ONE_NUMBER("012.5");
		SAME("%#x|%#o|%#llx|%#12x|%#012x|%-#12x|%#.5o", i, i, ll, i, i,
		    i, i);
		SAME("%+d|% d|%+5d|% 05d|%+.3d|%+lld", i, i, i, i, i, ll);
		SAME("%hhd|%hhu|%hd|%hu|%hhx", i, i, i, i, i);
		SAME("%zu|%zx|%zd|%jd|%td", (size_t)l, (size_t)l, (ssize_t)l,
		    (intmax_t)ll, (ptrdiff_t)l);
		SAME("%*d|%-*d|%*d|%.*d", 9, i, 9, i, -9, i, 4, i);
	}
	SAME("%d %s %u %c %% %lld end", 1, "two", 3U, '4', 5LL);
}
#pragma GCC diagnostic pop

static void
test_strings(void)
{
	static const char raw[4] = { 'X', 'F', 'S', 'B' };
	char a[8];

	SAME("%s|%10s|%-10s|%.2s|%10.2s|%.0s", "abc", "abc", "abc", "abc",
	    "abc", "abc");
	SAME("%.*s|%c|%3c|%-3c|", 4, raw, 'x', 'y', 'z');
	GIVES("(null)", "%s", (const char *)NULL);

	memset(a, 'z', sizeof(a));
	CHECK(snprintf(a, 4, "%s", "abcdef") == 6);
	CHECK(memcmp(a, "abc\0zzzz", 8) == 0);
	CHECK(snprintf(NULL, 0, "%d", 12345) == 5);
	CHECK(scnprintf(a, 4, "%s", "abcdef") == 3);
	CHECK(scnprintf(a, 4, "%s", "ab") == 2);
	CHECK(scnprintf(a, 0, "%s", "ab") == 0);
	CHECK(memcmp(a, "ab\0", 3) == 0);
}

static int
nested(char *buf, size_t size, const char *fmt, ...)
{
	struct va_format vaf;
	va_list ap;
	int n;

	va_start(ap, fmt);
	vaf.fmt = fmt;
	vaf.va = &ap;
	/* Twice, since the arguments must not be used up. */
	n = snprintf(buf, size, "[%pV] [%pV] %d", &vaf, &vaf, 9);
	va_end(ap);
	return n;
}

static void
test_pointers(void)
{
	static const uuid_t u = { { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd,
	    0xef, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef } };
	char a[200], b[200];
	uuid_t v;

	GIVES("01234567-89ab-cdef-0123-456789abcdef 7", "%pU %d", &u, 7);
	GIVES("sda1:", "%pg:", (const void *)"sda1");
	nested(a, sizeof(a), "%d %s %llu", 5, "x", 1ULL << 40);
	CHECK(strcmp(a, "[5 x 1099511627776] [5 x 1099511627776] 9") == 0);
	snprintf(a, sizeof(a), "%px", (void *)(uintptr_t)0xabc);
	CHECK(strlen(a) == 2 * sizeof(void *));
	CHECK(strcmp(a + strlen(a) - 4, "0abc") == 0);
	GIVES("xport_printk+0x0 xport_printk+0x10", "%pS %ps",
	    (void *)xport_printk, (void *)((uintptr_t)xport_printk + 16));
	GIVES("xport_printk-0x10.", "%pS.",
	    (void *)((uintptr_t)xport_printk - 16));

	/* The address does not show, the same one looks the same. */
	snprintf(a, sizeof(a), "%p", (void *)a);
	snprintf(b, sizeof(b), "%px", (void *)a);
	CHECK(strstr(b, a) == NULL);
	snprintf(b, sizeof(b), "%p", (void *)a);
	CHECK(strcmp(a, b) == 0);
	snprintf(b, sizeof(b), "%p", (void *)b);
	CHECK(strcmp(a, b) != 0);

	/* What is not known is shown and takes no argument. */
	GIVES("1 %n %d", "%d %n %d", 1);
	GIVES("%f", "%f", 1.0);
	GIVES("100%", "100%");

	uuid_copy(&v, &u);
	CHECK(uuid_equal(&u, &v) && !uuid_is_null(&v));
	v.b[15] ^= 1;
	CHECK(!uuid_equal(&u, &v));
	memset(&v, 0, sizeof(v));
	CHECK(uuid_is_null(&v));
}

static void
test_kstrto(void)
{
	unsigned long long ull = 5;
	unsigned int u = 5;
	int i = 5;
	bool b = false;

	CHECK(kstrtoint("12\n", 0, &i) == 0 && i == 12);
	CHECK(kstrtoint("-0x1f", 0, &i) == 0 && i == -31);
	CHECK(kstrtoint("017", 0, &i) == 0 && i == 15);
	CHECK(kstrtoint("017", 10, &i) == 0 && i == 17);
	CHECK(kstrtoint("-2147483648", 0, &i) == 0 && i == INT_MIN);
	i = 5;
	CHECK(kstrtoint("2147483648", 0, &i) == -ERANGE && i == 5);
	CHECK(kstrtoint("-2147483649", 0, &i) == -ERANGE);
	CHECK(kstrtoint("", 0, &i) == -EINVAL);
	CHECK(kstrtoint("-", 0, &i) == -EINVAL);
	CHECK(kstrtoint("0x", 0, &i) == -EINVAL);
	CHECK(kstrtoint("12 ", 0, &i) == -EINVAL);
	CHECK(kstrtoint("1\n\n", 0, &i) == -EINVAL && i == 5);
	CHECK(kstrtoint(KERN_ERR, 0, &i) == -EINVAL);
	CHECK(kstrtouint("4294967295", 0, &u) == 0 && u == UINT_MAX);
	CHECK(kstrtouint("4294967296", 0, &u) == -ERANGE);
	CHECK(kstrtouint("-1", 0, &u) == -EINVAL);
	CHECK(kstrtoull("18446744073709551615", 0, &ull) == 0 &&
	    ull == ULLONG_MAX);
	CHECK(kstrtoull("18446744073709551616", 0, &ull) == -ERANGE);
	CHECK(kstrtobool("on", &b) == 0 && b);
	CHECK(kstrtobool("0\n", &b) == 0 && !b);
	CHECK(kstrtobool("Yes", &b) == 0 && b);
	CHECK(kstrtobool("oFF", &b) == 0 && !b);
	CHECK(kstrtobool("o", &b) == -EINVAL && kstrtobool("", &b) == -EINVAL);
}

static void
test_memory(void)
{
	char src[4] = { 'a', 'b', 'c', 'd' }, dst[8], five[5];
	unsigned char z[100];

	memset(z, 0, sizeof(z));
	CHECK(memchr_inv(z, 0, sizeof(z)) == NULL);
	CHECK(memchr_inv(z, 0, 0) == NULL);
	z[77] = 1;
	CHECK(memchr_inv(z, 0, sizeof(z)) == &z[77]);
	CHECK(memchr_inv(z, 0, 77) == NULL);

	memset(dst, 'z', sizeof(dst));
	memtostr_pad(dst, src);
	CHECK(memcmp(dst, "abcd\0\0\0\0", 8) == 0);
	memtostr_pad(five, src);
	CHECK(memcmp(five, "abcd", 5) == 0);
	src[1] = '\0';
	memtostr_pad(five, src);
	CHECK(memcmp(five, "a\0\0\0", 5) == 0);
}

static int undone;

DEFINE_FREE(note, int *, if (_T != NULL) undone += *_T)
DEFINE_CLASS(num, int, undone += _T, v * 2, int v)
DEFINE_GUARD(cnt, int *, ++*_T, --*_T)

static void
test_cleanup(void)
{
	int one = 1, held = 0;

	undone = 0;
	{
		int *p __free(note) = &one;
		int *q __free(note) = NULL;
		CLASS(num, n)(21);

		CHECK(p != NULL && q == NULL && n == 42 && undone == 0);
	}
	CHECK(undone == 43);
	{
		guard(cnt)(&held);
		guard(cnt)(&held);
		CHECK(held == 2);
	}
	CHECK(held == 0);
}

void
test_text(void)
{
	test_numbers();
	test_strings();
	test_pointers();
	test_kstrto();
	test_memory();
	test_cleanup();
}

static int
limited(struct ratelimit_state *rs, int n)
{
	int passed = 0;

	while (n-- > 0)
		passed += __ratelimit(rs) ? 1 : 0;
	return passed;
}

static void
test_ratelimit(void)
{
	static DEFINE_RATELIMIT_STATE(rs, 5 * HZ, 10);
	struct ratelimit_state two;

	test_uptime = 1000000000ULL;
	test_log_clear();
	rs = (struct ratelimit_state) { .interval = 5 * HZ, .burst = 10 };
	CHECK(limited(&rs, 25) == 10 && test_log[0] == '\0');
	test_uptime += 4999000000ULL;
	CHECK(limited(&rs, 1) == 0);
	test_uptime += 1000000ULL;
	CHECK(limited(&rs, 1) == 1);
	CHECK(strcmp(test_log, "limited: 16 messages left out\n") == 0);
	ratelimit_state_init(&two, 0, 1);
	CHECK(limited(&two, 5) == 5);
	test_uptime = 0;
}

static int
warn_twice(void)
{
	int i, n = 0;

	for (i = 0; i < 3; i++)
		if (WARN_ON_ONCE(i > 0))
			n++;
	return n;
}

void
test_messages(void)
{
	static bool again;
	char big[1000], a[40];
	unsigned char bytes[18];
	int i;

	/* Before the init there is no secret, so no number either. */
	if (!again) {
		snprintf(a, sizeof(a), "%p", (void *)a);
		CHECK(strcmp(a, "(ptr)") == 0);
	}

	test_log_clear();
	printk(KERN_ERR "XFS (%s): %d\n", "sda", 5);
	CHECK(strcmp(test_log, "XFS (sda): 5\n") == 0 && test_log_level == 3);
	test_log_clear();
	printk("%sno newline", KERN_INFO);
	CHECK(strcmp(test_log, "no newline\n") == 0 && test_log_level == 6);
	test_log_clear();
	printk("plain %s", "%s%n");
	CHECK(strcmp(test_log, "plain %s%n\n") == 0 && test_log_level == 4);
	test_log_clear();
	printk(KERN_CONT "x\033[2Jy\n");
	CHECK(strcmp(test_log, "x?[2Jy\n") == 0);

	memset(big, 'b', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	test_log_clear();
	CHECK(printk(KERN_ALERT "%s\n", big) == 1002);
	CHECK(strlen(test_log) == 1000 && test_log[998] == 'b');
	test_nosleep_fails = true;
	test_log_clear();
	printk(KERN_ALERT "%s\n", big);
	CHECK(strlen(test_log) == 254 && test_log[253] == '\n');
	test_nosleep_fails = false;

	for (i = 0; i < 18; i++)
		bytes[i] = (unsigned char)(i + 0x38);
	test_log_clear();
	print_hex_dump(KERN_ALERT, "", DUMP_PREFIX_OFFSET, 16, 1, bytes, 18, 1);
	CHECK(strcmp(test_log,
	    "00000000: 38 39 3a 3b 3c 3d 3e 3f 40 41 42 43 44 45 46 47  "
	    "89:;<=>?@ABCDEFG\n"
	    "00000010: 48 49                                            "
	    "HI\n") == 0);
	CHECK(test_log_level == 1);

	test_log_clear();
	CHECK(!WARN_ON(0) && test_log[0] == '\0');
	CHECK(WARN_ON(5) && strstr(test_log, "text.c") != NULL);
	test_log_clear();
	CHECK(warn_twice() == 2);
	if (!again)
		CHECK(strchr(test_log, '\n') == strrchr(test_log, '\n') &&
		    test_log[0] != '\0');
	else
		CHECK(test_log[0] == '\0');
	test_ratelimit();
	again = true;
}
