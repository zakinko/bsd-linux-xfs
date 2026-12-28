/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_CPUMASK_H_
#define _PORT_LINUX_CPUMASK_H_

#include <linux/compiler.h>

/*
 * Numbers of CPUs run from 0 to xport_ncpu() - 1.  On a machine with more
 * than XPORT_NR_CPUS several of them share a number.
 */
#define XPORT_NR_CPUS		256
#define XPORT_LONG_BITS		(8 * (unsigned int)sizeof(unsigned long))

struct cpumask {
	unsigned long	bits[XPORT_NR_CPUS / (8 * sizeof(unsigned long))];
};

unsigned int xport_ncpu(void);
unsigned int xport_cpumask_next(unsigned int, const struct cpumask *);

#define nr_cpu_ids		xport_ncpu()
#define num_possible_cpus()	xport_ncpu()
#define num_online_cpus()	xport_ncpu()

#define for_each_possible_cpu(cpu)					\
	for ((cpu) = 0; (unsigned int)(cpu) < nr_cpu_ids; (cpu)++)

#define for_each_cpu(cpu, mask)						\
	for ((cpu) = xport_cpumask_next(0, mask);			\
	    (unsigned int)(cpu) < nr_cpu_ids;				\
	    (cpu) = xport_cpumask_next((unsigned int)(cpu) + 1, mask))

static inline _Bool
cpumask_test_cpu(unsigned int cpu, const struct cpumask *m)
{
	return (READ_ONCE(m->bits[cpu / XPORT_LONG_BITS]) >>
	    (cpu % XPORT_LONG_BITS)) & 1;
}

static inline _Bool
cpumask_test_and_set_cpu(unsigned int cpu, struct cpumask *m)
{
	unsigned long bit = 1UL << (cpu % XPORT_LONG_BITS);
	unsigned long old;

	xport_full_barrier();
	old = __atomic_fetch_or(&m->bits[cpu / XPORT_LONG_BITS], bit,
	    __ATOMIC_SEQ_CST);
	xport_full_barrier();
	return (old & bit) != 0;
}

static inline void
cpumask_clear_cpu(unsigned int cpu, struct cpumask *m)
{
	unsigned long bit = 1UL << (cpu % XPORT_LONG_BITS);

	(void)__atomic_fetch_and(&m->bits[cpu / XPORT_LONG_BITS], ~bit,
	    __ATOMIC_RELAXED);
}

#endif /* _PORT_LINUX_CPUMASK_H_ */
