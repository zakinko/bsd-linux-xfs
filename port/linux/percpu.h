/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_PERCPU_H_
#define _PORT_LINUX_PERCPU_H_

#include "os.h"
#include <linux/smp.h>

/*
 * One object for each CPU, each in cache lines of its own.  The pointer is
 * to that of CPU 0.
 */
#define XPORT_PERCPU_STRIDE(size)					\
	(((size) + XPORT_CACHE_LINE - 1) & ~(size_t)(XPORT_CACHE_LINE - 1))

void	*xport_percpu_alloc(size_t);
void	 xport_percpu_free(void *);

#define alloc_percpu(type)	((type *)xport_percpu_alloc(sizeof(type)))
#define free_percpu(p)		xport_percpu_free(p)

#define per_cpu_ptr(p, cpu)						\
	((__typeof__(*(p)) *)(void *)((char *)(p) +			\
	    (size_t)(cpu) * XPORT_PERCPU_STRIDE(sizeof(*(p)))))
#define this_cpu_ptr(p)		per_cpu_ptr(p, xport_cpu())

#endif /* _PORT_LINUX_PERCPU_H_ */
