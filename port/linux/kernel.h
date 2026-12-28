/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_KERNEL_H_
#define _PORT_LINUX_KERNEL_H_

#include <linux/align.h>
#include <linux/array_size.h>
#include <linux/bitops.h>
#include <linux/build_bug.h>
#include <linux/container_of.h>
#include <linux/kconfig.h>
#include <linux/limits.h>
#include <linux/log2.h>
#include <linux/math.h>
#include <linux/minmax.h>
#include <linux/printk.h>
#include <linux/stddef.h>
#include <linux/stringify.h>
#include <linux/types.h>
#include <asm/byteorder.h>

#undef upper_32_bits
#define upper_32_bits(n)	((u32)((u64)(n) >> 32))
#undef lower_32_bits
#define lower_32_bits(n)	((u32)((n) & 0xffffffff))

/* Where the caller will go on, and where this is. */
#undef _RET_IP_
#define _RET_IP_	((unsigned long)__builtin_return_address(0))
#undef _THIS_IP_
#define _THIS_IP_	({ __label__ xport_l; xport_l: (unsigned long)&&xport_l; })

/*
 * The whole string must be a number, but for one newline at the end.  Base 0
 * takes 0x and 0 for what they mean in C.  Returns 0, -EINVAL, or -ERANGE,
 * and leaves *res alone if not 0.
 */
#define kstrtoull	xport_kstrtoull
#define kstrtouint	xport_kstrtouint
#define kstrtoint	xport_kstrtoint
#define kstrtobool	xport_kstrtobool
int __must_check xport_kstrtoull(const char *s, unsigned int base,
	    unsigned long long *res);
int __must_check xport_kstrtouint(const char *s, unsigned int base,
	    unsigned int *res);
int __must_check xport_kstrtoint(const char *s, unsigned int base, int *res);

/* y, t, 1, on and n, f, 0, off, in either case; the rest is not looked at. */
int __must_check xport_kstrtobool(const char *s, bool *res);

#endif /* _PORT_LINUX_KERNEL_H_ */
