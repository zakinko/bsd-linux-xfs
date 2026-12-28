/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_TIME64_H_
#define _PORT_LINUX_TIME64_H_

#include <linux/types.h>

/* How a structure of xfs_fs.h spells the type of tv_sec. */
typedef long __kernel_long_t;

typedef int64_t time64_t;

struct timespec64 {
	time64_t	tv_sec;
	long		tv_nsec;
};

#ifndef MSEC_PER_SEC
#define MSEC_PER_SEC	1000L
#endif
#ifndef NSEC_PER_SEC
#define NSEC_PER_SEC	1000000000L
#endif

static inline bool
timespec64_equal(const struct timespec64 *a, const struct timespec64 *b)
{
	return a->tv_sec == b->tv_sec && a->tv_nsec == b->tv_nsec;
}

#endif /* _PORT_LINUX_TIME64_H_ */
