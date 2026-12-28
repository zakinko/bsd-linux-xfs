/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RANDOM_H_
#define _PORT_LINUX_RANDOM_H_

#include <linux/types.h>

#define get_random_u32		xport_random_u32
#define get_random_u32_below	xport_random_u32_below

u32	xport_random_u32(void);
u32	xport_random_u32_below(u32 ceil);	/* 0 to ceil - 1, all alike */

#endif /* _PORT_LINUX_RANDOM_H_ */
