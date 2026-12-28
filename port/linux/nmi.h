/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_NMI_H_
#define _PORT_LINUX_NMI_H_

/* Nobody watches for threads that take long. */
#define touch_softlockup_watchdog()	((void)0)

#endif /* _PORT_LINUX_NMI_H_ */
