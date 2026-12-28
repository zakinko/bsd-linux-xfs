/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Formatting and messages.
 *
 * Everything is formatted here and the system gets finished text.  Its own
 * printf would not know the %p extensions, and one kernel's need not know
 * %zu or agree with another's on the rest.
 */

#include <linux/ctype.h>
#include <linux/kernel.h>
#include <linux/math64.h>
#include <linux/uuid.h>
#include "printk.h"

/* Where the text goes.  len counts also what did not fit. */
struct out {
	char	*buf;
	size_t	 size;
	size_t	 len;
};

struct spec {
	bool	left;		/* - */
	bool	plus;		/* + */
	bool	space;
	bool	alt;		/* # */
	bool	zero;		/* 0 */
	int	width;
	int	prec;		/* -1: none */
	int	size;		/* of the argument, in bytes */
};

/*
 * What %p mixes addresses with, and whether it is set.  The flag is what
 * readers synchronise on: not every 32-bit machine has 64-bit atomics.
 */
static uint64_t ptr_secret;
static bool ptr_secret_set;

void
xport_printk_init(void)
{
	if (__atomic_load_n(&ptr_secret_set, __ATOMIC_ACQUIRE))
		return;
	os_random(&ptr_secret, sizeof(ptr_secret));
	__atomic_store_n(&ptr_secret_set, true, __ATOMIC_RELEASE);
}

static void
put(struct out *o, char c)
{
	if (o->len < o->size)
		o->buf[o->len] = c;
	o->len++;
}

static void
put_fill(struct out *o, char c, int n)
{
	while (n-- > 0)
		put(o, c);
}

static void
put_text(struct out *o, const struct spec *sp, const char *s, int len)
{
	int i;

	if (!sp->left)
		put_fill(o, ' ', sp->width - len);
	for (i = 0; i < len; i++)
		put(o, s[i]);
	if (sp->left)
		put_fill(o, ' ', sp->width - len);
}

static void
put_string(struct out *o, const struct spec *sp, const char *s)
{
	int len;

	if (s == NULL)
		s = "(null)";
	/* With a precision there need not be a NUL. */
	for (len = 0; (sp->prec < 0 || len < sp->prec) && s[len] != '\0'; )
		len++;
	put_text(o, sp, s, len);
}

/* The digits of v, from the end of buf backwards; returns how many. */
static int
digits(char *end, u64 v, unsigned int base, bool upper)
{
	const char *set = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	int n = 0;
	u32 d;

	for (; v != 0; n++) {
		v = div_u64_rem(v, base, &d);
		*--end = set[d];
	}
	return n;
}

static void
put_number(struct out *o, const struct spec *sp, u64 v, char conv, bool neg)
{
	unsigned int base = conv == 'o' ? 8 : (conv | 0x20) == 'x' ? 16 : 10;
	char buf[24], prefix[2] = { 0 };
	int n, zeros, np = 0;

	n = digits(buf + sizeof(buf), v, base, conv == 'X');
	if (neg)
		prefix[np++] = '-';
	else if (sp->plus)
		prefix[np++] = '+';
	else if (sp->space)
		prefix[np++] = ' ';
	else if (sp->alt && base == 16 && v != 0) {
		prefix[np++] = '0';
		prefix[np++] = conv;
	}

	/* At least one digit, unless the precision is zero. */
	zeros = (sp->prec < 0 ? 1 : sp->prec) - n;
	if (sp->alt && base == 8 && zeros < 1)
		zeros = 1;
	if (zeros < 0)
		zeros = 0;
	if (sp->zero && !sp->left && sp->prec < 0 &&
	    sp->width > np + zeros + n)
		zeros = sp->width - np - n;

	if (!sp->left)
		put_fill(o, ' ', sp->width - np - zeros - n);
	if (np > 0)
		put(o, prefix[0]);
	if (np > 1)
		put(o, prefix[1]);
	put_fill(o, '0', zeros);
	for (np += zeros + n; n > 0; n--)
		put(o, buf[sizeof(buf) - n]);
	if (sp->left)
		put_fill(o, ' ', sp->width - np);
}

static void vformat(struct out *o, const char *fmt, va_list ap);

static void
put_va_format(struct out *o, const struct va_format *vaf)
{
	va_list ap;

	va_copy(ap, *vaf->va);
	vformat(o, vaf->fmt, ap);
	va_end(ap);
}

/* A name for a piece of code. */
static void
put_symbol(struct out *o, const struct spec *sp, const void *p)
{
#ifdef OS_HAS_SYMBOL
	char name[128];

	os_symbol(p, name, sizeof(name));
	put_string(o, sp, name);
#else
	/*
	 * Relative to a function in the same module, which nm can resolve
	 * and which does not tell where the kernel is loaded.
	 */
	struct spec num = { .prec = -1 };
	intptr_t d = (intptr_t)((uintptr_t)p - (uintptr_t)xport_printk);

	put_string(o, sp, "xport_printk");
	put(o, d < 0 ? '-' : '+');
	put(o, '0');
	put(o, 'x');
	put_number(o, &num, d < 0 ? -(u64)d : (u64)d, 'x', false);
#endif
}

static void
put_uuid(struct out *o, const struct spec *sp, const uuid_t *u)
{
	static const char hex[] = "0123456789abcdef";
	char buf[36], *p = buf;
	int i;

	if (u == NULL) {
		put_string(o, sp, NULL);
		return;
	}
	for (i = 0; i < UUID_SIZE; i++) {
		if (i == 4 || i == 6 || i == 8 || i == 10)
			*p++ = '-';
		*p++ = hex[u->b[i] >> 4];
		*p++ = hex[u->b[i] & 15];
	}
	put_text(o, sp, buf, sizeof(buf));
}

/*
 * The same number for the same address, to tell objects apart, but not the
 * address.
 */
static void
put_hidden(struct out *o, const struct spec *sp, const void *p)
{
	struct spec num = *sp;
	uint64_t h;

	if (p == NULL || !__atomic_load_n(&ptr_secret_set, __ATOMIC_ACQUIRE)) {
		put_string(o, sp, p == NULL ? NULL : "(ptr)");
		return;
	}
	h = ((uintptr_t)p ^ ptr_secret) * 0x9e3779b97f4a7c15ULL;
	h = (h ^ (h >> 32) ^ (ptr_secret << 17)) * 0xd6e8feb86659fd93ULL;
	num.prec = 8;
	put_number(o, &num, h >> 32, 'x', false);
}

/* Returns whether the letter after %p was one of ours. */
static bool
put_pointer(struct out *o, const struct spec *sp, const char *ext,
    const void *p)
{
	struct spec num = *sp;

	switch (*ext) {
	case 'V':
		put_va_format(o, p);
		return true;
	case 'S':
	case 's':
		put_symbol(o, sp, p);
		return true;
	case 'U':
		put_uuid(o, sp, p);
		return true;
	case 'g':
		put_string(o, sp, p == NULL ? NULL : xport_bdev_name(p));
		return true;
	case 'x':
		num.prec = 2 * sizeof(p);
		put_number(o, &num, (uintptr_t)p, 'x', false);
		return true;
	default:
		put_hidden(o, sp, p);
		return false;
	}
}

static const char *
parse_flags(const char *f, struct spec *sp)
{
	for (;; f++) {
		switch (*f) {
		case '-':
			sp->left = true;
			break;
		case '+':
			sp->plus = true;
			break;
		case ' ':
			sp->space = true;
			break;
		case '#':
			sp->alt = true;
			break;
		case '0':
			sp->zero = true;
			break;
		default:
			return f;
		}
	}
}

/* More than any message needs, and small enough to be added up. */
#define FIELD_MAX	4096

static const char *
parse_int(const char *f, int *v)
{
	for (*v = 0; *f >= '0' && *f <= '9'; f++)
		if (*v < FIELD_MAX)
			*v = *v * 10 + (*f - '0');
	return f;
}

static const char *
parse_size(const char *f, struct spec *sp)
{
	switch (*f) {
	case 'h':
		sp->size = f[1] == 'h' ? 1 : 2;
		return f[1] == 'h' ? f + 2 : f + 1;
	case 'l':
		sp->size = f[1] == 'l' ? sizeof(long long) : sizeof(long);
		return f[1] == 'l' ? f + 2 : f + 1;
	case 'L':
	case 'q':
	case 'j':
		sp->size = 8;
		return f + 1;
	case 'z':
	case 't':
		sp->size = sizeof(size_t);
		return f + 1;
	default:
		sp->size = sizeof(int);
		return f;
	}
}

/* v holds an argument of that many bytes; bring it to 64 bits. */
static s64
sign_extend(u64 v, int size)
{
	switch (size) {
	case 1:
		return (s8)v;
	case 2:
		return (s16)v;
	case 4:
		return (s32)v;
	default:
		return (s64)v;
	}
}

static u64
zero_extend(u64 v, int size)
{
	return size == 8 ? v : v & ((1ULL << (size * 8)) - 1);
}

/*
 * A va_list may be an array, which a function gets as a pointer, so the
 * address of one cannot be passed on.  Inside a structure it can.
 */
struct args {
	va_list	ap;
};

static u64
next_integer(struct args *a, int size)
{
	return size == 8 ? va_arg(a->ap, unsigned long long) :
	    va_arg(a->ap, unsigned int);
}

static const char *
parse_field(const char *f, struct spec *sp, struct args *a)
{
	f = parse_flags(f, sp);
	if (*f == '*') {
		f++;
		sp->width = va_arg(a->ap, int);
		if (sp->width < 0) {
			sp->left = true;
			sp->width = sp->width < -FIELD_MAX ? FIELD_MAX :
			    -sp->width;
		}
	} else
		f = parse_int(f, &sp->width);
	if (sp->width > FIELD_MAX)
		sp->width = FIELD_MAX;

	sp->prec = -1;
	if (*f == '.') {
		if (*++f == '*') {
			f++;
			sp->prec = va_arg(a->ap, int);
		} else
			f = parse_int(f, &sp->prec);
	}
	return parse_size(f, sp);
}

/*
 * One conversion, from behind the %.  Returns what follows it, or NULL if it
 * is not known.
 */
static const char *
convert(struct out *o, const char *f, struct args *a)
{
	struct spec sp = { .prec = -1 };
	char c;
	s64 v;

	f = parse_field(f, &sp, a);
	switch (*f) {
	case '%':
		put(o, '%');
		break;
	case 'c':
		c = (char)va_arg(a->ap, int);
		put_text(o, &sp, &c, 1);
		break;
	case 's':
		put_string(o, &sp, va_arg(a->ap, const char *));
		break;
	case 'd':
	case 'i':
		v = sign_extend(next_integer(a, sp.size), sp.size);
		put_number(o, &sp, v < 0 ? -(u64)v : (u64)v, 'd', v < 0);
		break;
	case 'u':
	case 'o':
	case 'x':
	case 'X':
		/* A sign is only for signed ones. */
		sp.plus = sp.space = false;
		put_number(o, &sp,
		    zero_extend(next_integer(a, sp.size), sp.size), *f, false);
		break;
	case 'p':
		if (put_pointer(o, &sp, f + 1, va_arg(a->ap, const void *)))
			f++;
		break;
	default:
		return NULL;
	}
	return f + 1;
}

static void
vformat(struct out *o, const char *fmt, va_list ap)
{
	struct args a;
	const char *next;

	va_copy(a.ap, ap);
	while (*fmt != '\0') {
		if (*fmt != '%') {
			put(o, *fmt++);
			continue;
		}
		next = convert(o, fmt + 1, &a);
		if (next == NULL) {
			/*
			 * There is no telling what its argument was, nor so
			 * where the others are: show the rest as it is.
			 */
			while (*fmt != '\0')
				put(o, *fmt++);
			break;
		}
		fmt = next;
	}
	va_end(a.ap);
}

/*
 * As vsnprintf in C, for %d %i %u %o %x %X %c %s %p %% with flags, width,
 * precision and the lengths hh h l ll j z t (also L and q for ll), and
 *
 *	%pV	a struct va_format
 *	%pU	a uuid, in lower case
 *	%pg	the name of a struct block_device
 *	%pS %ps	where in the code
 *	%px	an address as it is
 *	%p	something that stands for the address
 *
 * There is no floating point and no %n.  Any context.
 */
int
xport_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
	struct out o = { .buf = buf, .size = size };

	vformat(&o, fmt, ap);
	if (size > 0)
		buf[o.len < size ? o.len : size - 1] = '\0';
	return (int)o.len;
}

int
xport_snprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = xport_vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	return n;
}

int
xport_scnprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int n;

	if (size == 0)
		return 0;
	va_start(ap, fmt);
	n = xport_vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	return (size_t)n < size ? n : (int)(size - 1);
}

/*
 * Messages.
 */
static void
log_text(int level, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	os_vlog(level, fmt, ap);
	va_end(ap);
}

/*
 * Some of the text may come from a disk.  Leave nothing in it that a
 * terminal would obey.
 */
static void
clean_text(char *s)
{
	for (; *s != '\0'; s++)
		if (!xport_isprint((unsigned char)*s) && *s != '\n' &&
		    *s != '\t')
			*s = '?';
}

/*
 * The system gets whole lines.  What was to go on with the line before
 * becomes one of its own, since by then others may have written.
 */
static void
log_message(char *s)
{
	int level = 4;
	size_t len;

	if (s[0] == '\001' && s[1] != '\0') {
		if (s[1] >= '0' && s[1] <= '7')
			level = s[1] - '0';
		s += 2;
	}
	clean_text(s);
	len = strlen(s);
	log_text(level, "%s%s", s, len > 0 && s[len - 1] == '\n' ? "" : "\n");
}

int
xport_printk(const char *fmt, ...)
{
	char small[256], *buf = small;
	size_t size = sizeof(small);
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = xport_vsnprintf(small, sizeof(small), fmt, ap);
	va_end(ap);

	if ((size_t)n >= sizeof(small)) {
		/* Without memory the beginning will have to do. */
		buf = os_alloc((size_t)n + 1, OS_M_NOSLEEP);
		if (buf != NULL) {
			size = (size_t)n + 1;
			va_start(ap, fmt);
			(void)xport_vsnprintf(buf, size, fmt, ap);
			va_end(ap);
		} else
			buf = small;
	}
	log_message(buf);
	if (buf != small)
		os_free(buf, size);
	return n;
}

/* One line: the offset, the bytes, and the same as text. */
static void
dump_line(const char *level, const char *prefix, size_t offset,
    const unsigned char *p, int n, int rowsize, bool ascii)
{
	char hex[32 * 3 + 1], text[32 + 1];
	int i;

	for (i = 0; i < rowsize; i++) {
		if (i < n)
			(void)xport_snprintf(hex + 3 * i, 4, "%02x ", p[i]);
		else
			(void)xport_snprintf(hex + 3 * i, 4, "   ");
	}
	for (i = 0; i < n; i++)
		text[i] = xport_isprint(p[i]) ? (char)p[i] : '.';
	text[n] = '\0';
	printk("%s%s%08zx: %s %s\n", level, prefix, offset, hex,
	    ascii ? text : "");
}

/* XFS dumps single bytes; rows are of 16 or 32. */
void
xport_hex_dump(const char *level, const char *prefix, int prefix_type,
    int rowsize, int groupsize, const void *data, size_t len, bool ascii)
{
	const unsigned char *p = data;
	size_t off, n;

	if (rowsize != 32)
		rowsize = 16;
	for (off = 0; off < len; off += n) {
		n = len - off < (size_t)rowsize ? len - off : (size_t)rowsize;
		dump_line(level, prefix, off, p + off, (int)n, rowsize, ascii);
	}
}
