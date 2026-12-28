/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_JIFFIES_H_
#define _PORT_LINUX_JIFFIES_H_

#include "os.h"

/*
 * The clock in ticks.  A tick is ours to choose; nothing runs at this rate.
 */
#ifndef HZ
#define HZ	1000
#endif

#define XPORT_TICK_NSEC		(1000000000ULL / HZ)

/* The longest time that is not taken for one in the past. */
#define MAX_JIFFY_OFFSET	((unsigned long)__LONG_MAX__ / 2)

#define jiffies			((unsigned long)(os_uptime() / XPORT_TICK_NSEC))

/* These work across the point where the count starts over. */
#define time_after(a, b)	((long)((unsigned long)(b) - (unsigned long)(a)) < 0)
#define time_before(a, b)	time_after(b, a)

unsigned long xport_msecs_to_jiffies(unsigned int);
#define msecs_to_jiffies(m)	xport_msecs_to_jiffies(m)
#define secs_to_jiffies(s)	((unsigned long)(s) * HZ)
#define jiffies_to_msecs(j)	((unsigned int)((j) * (1000 / HZ)))

#endif /* _PORT_LINUX_JIFFIES_H_ */
