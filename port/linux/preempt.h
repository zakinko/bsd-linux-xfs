/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_PREEMPT_H_
#define _PORT_LINUX_PREEMPT_H_

/*
 * XFS turns preemption off to have a CPU's share of some data to itself.
 * See smp.h for how that is had without knowing how to turn it off.
 */
void	 xport_cpu_enter(void);
void	 xport_cpu_exit(void);

#define preempt_disable()	xport_cpu_enter()
#define preempt_enable()	xport_cpu_exit()

#endif /* _PORT_LINUX_PREEMPT_H_ */
