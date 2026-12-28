/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/errno.h>
#include <linux/kernel.h>

static int
digit_value(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c |= 0x20;
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return 16;
}

/* Step over 0x if it is there and has a digit behind it. */
static const char *
skip_prefix(const char *s, unsigned int *base)
{
	bool hex = s[0] == '0' && (s[1] | 0x20) == 'x' &&
	    digit_value(s[2]) < 16;

	if (*base == 0)
		*base = hex ? 16 : (s[0] == '0' ? 8 : 10);
	return hex && *base == 16 ? s + 2 : s;
}

static int
parse_magnitude(const char *s, unsigned int base, unsigned long long *res)
{
	unsigned long long v = 0;
	bool over = false;
	const char *start;
	int d;

	s = skip_prefix(s, &base);
	for (start = s; (d = digit_value(*s)) < (int)base; s++) {
		over |= __builtin_mul_overflow(v, base, &v);
		over |= __builtin_add_overflow(v, (unsigned int)d, &v);
	}
	if (s == start)
		return -EINVAL;
	if (*s == '\n')
		s++;
	if (*s != '\0')
		return -EINVAL;
	if (over)
		return -ERANGE;
	*res = v;
	return 0;
}

int
xport_kstrtoull(const char *s, unsigned int base, unsigned long long *res)
{
	return parse_magnitude(*s == '+' ? s + 1 : s, base, res);
}

int
xport_kstrtouint(const char *s, unsigned int base, unsigned int *res)
{
	unsigned long long v;
	int error;

	error = xport_kstrtoull(s, base, &v);
	if (error)
		return error;
	if (v > UINT_MAX)
		return -ERANGE;
	*res = (unsigned int)v;
	return 0;
}

int
xport_kstrtoint(const char *s, unsigned int base, int *res)
{
	unsigned long long v;
	bool neg = *s == '-';
	int error;

	error = parse_magnitude(*s == '-' || *s == '+' ? s + 1 : s, base, &v);
	if (error)
		return error;
	if (v > (unsigned long long)INT_MAX + neg)
		return -ERANGE;
	*res = (int)(neg ? -(long long)v : (long long)v);
	return 0;
}

int
xport_kstrtobool(const char *s, bool *res)
{
	char c;

	if (s == NULL)
		return -EINVAL;
	c = s[0];
	if ((c | 0x20) == 'o') {
		/* "on" and "off" */
		c = (s[1] | 0x20) == 'n' ? '1' :
		    ((s[1] | 0x20) == 'f' ? '0' : '\0');
	}
	switch (c) {
	case 'y': case 'Y': case 't': case 'T': case '1':
		*res = true;
		return 0;
	case 'n': case 'N': case 'f': case 'F': case '0':
		*res = false;
		return 0;
	default:
		return -EINVAL;
	}
}
