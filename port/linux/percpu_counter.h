/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_PERCPU_COUNTER_H_
#define _PORT_LINUX_PERCPU_COUNTER_H_

#include <linux/types.h>
#include <linux/gfp.h>
#include <linux/spinlock.h>
#include <linux/percpu.h>

/*
 * A counter that is cheap to change and dear to read.  Each CPU's share stays
 * within the batch of zero, so "count" alone is off by less than the batch
 * times the number of CPUs.
 */
struct percpu_counter {
	spinlock_t	 lock;
	int64_t		 count;
	long		*shares;
};

int	 xport_pcc_init(struct percpu_counter *, int64_t);
void	 xport_pcc_destroy(struct percpu_counter *);
void	 xport_pcc_set(struct percpu_counter *, int64_t);
void	 xport_pcc_add(struct percpu_counter *, int64_t, int32_t);
int64_t	 xport_pcc_read(struct percpu_counter *);
int64_t	 xport_pcc_sum(struct percpu_counter *);
int	 xport_pcc_compare(struct percpu_counter *, int64_t, int32_t);
int32_t	 xport_pcc_batch(void);

#define percpu_counter_init(c, n, gfp)	((void)(gfp), xport_pcc_init(c, n))
#define percpu_counter_destroy(c)	xport_pcc_destroy(c)
#define percpu_counter_set(c, n)	xport_pcc_set(c, n)
#define percpu_counter_add_batch(c, n, b)	xport_pcc_add(c, n, b)
#define percpu_counter_add(c, n)	xport_pcc_add(c, n, xport_pcc_batch())
#define percpu_counter_inc(c)		percpu_counter_add(c, 1)
#define percpu_counter_dec(c)		percpu_counter_add(c, -1)
#define percpu_counter_read(c)		xport_pcc_read(c)
#define percpu_counter_sum(c)		xport_pcc_sum(c)

/* Less than, equal to or greater than zero, as the counter is to n. */
#define __percpu_counter_compare(c, n, b)	xport_pcc_compare(c, n, b)
#define percpu_counter_compare(c, n)					\
	xport_pcc_compare(c, n, xport_pcc_batch())

/* For counters that cannot be below zero, though their reading can. */
static inline int64_t
percpu_counter_read_positive(struct percpu_counter *c)
{
	int64_t n = percpu_counter_read(c);

	return n > 0 ? n : 0;
}

static inline int64_t
percpu_counter_sum_positive(struct percpu_counter *c)
{
	int64_t n = percpu_counter_sum(c);

	return n > 0 ? n : 0;
}

#endif /* _PORT_LINUX_PERCPU_COUNTER_H_ */
