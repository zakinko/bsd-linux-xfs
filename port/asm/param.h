/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_ASM_PARAM_H_
#define _PORT_ASM_PARAM_H_

/*
 * Jiffies are counted from os_uptime and have nothing to do with the clock
 * interrupt, so this can be the same everywhere: one is a millisecond.
 */
#undef HZ
#define HZ	1000

#endif /* _PORT_ASM_PARAM_H_ */
