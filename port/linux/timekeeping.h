/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_TIMEKEEPING_H_
#define _PORT_LINUX_TIMEKEEPING_H_

#include <linux/ktime.h>

#define ktime_get_real_seconds		xport_real_seconds
#define ktime_get_real_ts64		xport_real_ts64
#define ktime_get_coarse_real_ts64	xport_real_ts64

time64_t xport_real_seconds(void);
void	 xport_real_ts64(struct timespec64 *);

#endif /* _PORT_LINUX_TIMEKEEPING_H_ */
