/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_DELAY_H_
#define _PORT_LINUX_DELAY_H_

#include <linux/sched.h>

void	 xport_msleep(unsigned int);
void	 xport_mdelay(unsigned int);	/* does not sleep */

#define msleep(ms)	xport_msleep(ms)
#define mdelay(ms)	xport_mdelay(ms)

#endif /* _PORT_LINUX_DELAY_H_ */
