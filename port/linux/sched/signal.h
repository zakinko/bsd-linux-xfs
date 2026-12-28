/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SCHED_SIGNAL_H_
#define _PORT_LINUX_SCHED_SIGNAL_H_

#include <linux/sched.h>

/* XFS only ever asks about the caller. */
bool	 xport_signal_pending(void);
bool	 xport_fatal_signal_pending(void);

#define signal_pending(t)	((void)(t), xport_signal_pending())
#define fatal_signal_pending(t)	((void)(t), xport_fatal_signal_pending())

#endif /* _PORT_LINUX_SCHED_SIGNAL_H_ */
