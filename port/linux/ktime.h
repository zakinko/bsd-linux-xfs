/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_KTIME_H_
#define _PORT_LINUX_KTIME_H_

#include "os.h"
#include <linux/types.h>
#include <linux/time64.h>

/* Nanoseconds on a clock that does not go back. */
typedef int64_t ktime_t;

#define ktime_get()		((ktime_t)os_uptime())
#define ktime_add_ns(t, ns)	((ktime_t)((t) + (int64_t)(ns)))

enum hrtimer_mode {
	HRTIMER_MODE_ABS,
};

/* 0 if the time was reached, -EINTR if something woke us before. */
#define schedule_hrtimeout(t, mode)	xport_schedule_hrtimeout(t, mode)
int	 xport_schedule_hrtimeout(const ktime_t *, enum hrtimer_mode);

#endif /* _PORT_LINUX_KTIME_H_ */
