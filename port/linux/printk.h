/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_PRINTK_H_
#define _PORT_LINUX_PRINTK_H_

#include <linux/kconfig.h>
#include <linux/ratelimit_types.h>
#include <linux/types.h>

/*
 * A message starts with its level: \001 and a digit, or c to say that it
 * goes on with the one before.
 */
#undef KERN_EMERG
#define KERN_EMERG	"\0010"
#undef KERN_ALERT
#define KERN_ALERT	"\0011"
#undef KERN_CRIT
#define KERN_CRIT	"\0012"
#undef KERN_ERR
#define KERN_ERR	"\0013"
#undef KERN_WARNING
#define KERN_WARNING	"\0014"
#undef KERN_NOTICE
#define KERN_NOTICE	"\0015"
#undef KERN_INFO
#define KERN_INFO	"\0016"
#undef KERN_DEBUG
#define KERN_DEBUG	"\0017"
#undef KERN_CONT
#define KERN_CONT	"\001c"

#undef LOGLEVEL_ERR
#define LOGLEVEL_ERR	3

/* The argument of %pV: a format and its arguments. */
struct va_format {
	const char	*fmt;
	va_list		*va;
};

/*
 * What the formats mean is written at xport_vsnprintf in port/printk.c.
 *
 * The compiler does not check the arguments: XFS prints 64-bit values with
 * %ll, as Linux has uint64_t as a long long everywhere, and where the system
 * has it as a long there would be a complaint about each of them.  Here the
 * two are the same size and taken alike.
 */
#undef printk
#define printk(...)		xport_printk(__VA_ARGS__)
#undef snprintf
#define snprintf(...)		xport_snprintf(__VA_ARGS__)
#undef vsnprintf
#define vsnprintf(...)		xport_vsnprintf(__VA_ARGS__)
#undef scnprintf
#define scnprintf(...)		xport_scnprintf(__VA_ARGS__)

int	xport_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int	xport_snprintf(char *buf, size_t size, const char *fmt, ...);
/* The same, but the value is what did fit, without the NUL. */
int	xport_scnprintf(char *buf, size_t size, const char *fmt, ...);
int	xport_printk(const char *fmt, ...);

#undef printk_ratelimited
#define printk_ratelimited(...)						\
	do {								\
		static DEFINE_RATELIMIT_STATE(xport_rs,			\
		    DEFAULT_RATELIMIT_INTERVAL, DEFAULT_RATELIMIT_BURST); \
		if (__ratelimit(&xport_rs))				\
			printk(__VA_ARGS__);				\
	} while (0)

/* Linux makes a list of all messages for tools; there is none here. */
#undef printk_index_subsys_emit
#define printk_index_subsys_emit(...)	do { } while (0)

#undef dump_stack
#define dump_stack()		os_backtrace()

/*
 * Bytes in hexadecimal and as text.  The offset is the only prefix there is.
 */
enum {
	DUMP_PREFIX_OFFSET
};
#undef print_hex_dump
#define print_hex_dump(...)	xport_hex_dump(__VA_ARGS__)
void	xport_hex_dump(const char *level, const char *prefix, int prefix_type,
	    int rowsize, int groupsize, const void *p, size_t len, bool ascii);

struct block_device;

/* For %pg.  Supplied with struct block_device. */
const char *xport_bdev_name(const struct block_device *);

#endif /* _PORT_LINUX_PRINTK_H_ */
