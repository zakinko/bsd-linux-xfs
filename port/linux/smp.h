/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SMP_H_
#define _PORT_LINUX_SMP_H_

#include <linux/preempt.h>
#include <linux/cpumask.h>

/*
 * A thread between get_cpu and put_cpu owns that CPU's share of the per-CPU
 * data: it holds a spin lock that stands for the CPU, so it may not sleep, no
 * other thread gets the same number, and its own number does not change even
 * if the system moves it.  Outside, the number is a hint.
 */
unsigned int xport_cpu(void);
unsigned int xport_get_cpu(void);

#define raw_smp_processor_id()	xport_cpu()
#define smp_processor_id()	xport_cpu()
#define get_cpu()		xport_get_cpu()
#define put_cpu()		xport_cpu_exit()

#endif /* _PORT_LINUX_SMP_H_ */
