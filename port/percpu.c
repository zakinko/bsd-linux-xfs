/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * CPUs, and data that each has a share of.
 */

#include "os.h"
#include <linux/percpu.h>
#include <linux/percpu_counter.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/errno.h>

/* One for each CPU number; see smp.h. */
static struct {
	spinlock_t	lock;
} ____cacheline_aligned cpu_locks[XPORT_NR_CPUS];

unsigned int
xport_ncpu(void)
{
	static unsigned int ncpu;	/* it must not change under XFS */
	unsigned int n = READ_ONCE(ncpu);

	if (likely(n != 0))
		return n;
	n = os_ncpu();
	if (n == 0)
		n = 1;
	else if (n > XPORT_NR_CPUS)
		n = XPORT_NR_CPUS;
	WRITE_ONCE(ncpu, n);
	return n;
}

static unsigned int
cpu_hint(void)
{
	unsigned int cpu = os_cpu();

	return likely(cpu < nr_cpu_ids) ? cpu : cpu % nr_cpu_ids;
}

unsigned int
xport_cpu(void)
{
	const struct task_struct *t = xport_current_or_null();

	if (t != NULL && t->cpu_depth > 0)
		return t->cpu;
	return cpu_hint();
}

void
xport_cpu_enter(void)
{
	struct task_struct *t = current;
	unsigned int cpu;

	if (t->cpu_depth == 0) {
		cpu = cpu_hint();
		spin_lock(&cpu_locks[cpu].lock);
		t->cpu = cpu;
	}
	t->cpu_depth++;
}

void
xport_cpu_exit(void)
{
	struct task_struct *t = current;

	if (t->cpu_depth == 0)
		os_panic("put_cpu without get_cpu");
	if (--t->cpu_depth == 0)
		spin_unlock(&cpu_locks[t->cpu].lock);
}

unsigned int
xport_get_cpu(void)
{

	xport_cpu_enter();
	return current->cpu;
}

/*
 * The first one not below "from" that is set, or nr_cpu_ids.
 */
unsigned int
xport_cpumask_next(unsigned int from, const struct cpumask *m)
{

	while (from < nr_cpu_ids && !cpumask_test_cpu(from, m))
		from++;
	return from;
}

/*
 * The size is a multiple of a cache line, so kmalloc aligns it to one.
 */
void *
xport_percpu_alloc(size_t size)
{
	size_t stride, *p;

	if (size == 0 || size > SIZE_MAX / XPORT_NR_CPUS / 2)
		return NULL;
	stride = (size + XPORT_CACHE_LINE - 1) & ~(size_t)(XPORT_CACHE_LINE - 1);
	p = kzalloc(XPORT_CACHE_LINE + stride * nr_cpu_ids, GFP_KERNEL);
	if (p == NULL)
		return NULL;
	*p = stride;
	return (char *)p + XPORT_CACHE_LINE;
}

void
xport_percpu_free(void *p)
{

	if (p != NULL)
		kfree((char *)p - XPORT_CACHE_LINE);
}

/*
 * Counters.  A share is changed without a lock, and may be another CPU's if
 * the thread was moved.  It only goes into "count" with the lock held, so the
 * sum of all that is seen with the lock is right.
 */

int
xport_pcc_init(struct percpu_counter *c, int64_t n)
{

	spin_lock_init(&c->lock);
	c->count = n;
	c->shares = alloc_percpu(long);
	return c->shares == NULL ? -ENOMEM : 0;
}

void
xport_pcc_destroy(struct percpu_counter *c)
{

	free_percpu(c->shares);
	c->shares = NULL;
}

/*
 * Linux's own rule of thumb is that it grows with the number of CPUs.
 */
int32_t
xport_pcc_batch(void)
{

	return nr_cpu_ids > 16 ? (int32_t)(2 * nr_cpu_ids) : 32;
}

/*
 * The lock is held.  Readers without it must not see half of the value.
 */
static void
pcc_count_add(struct percpu_counter *c, int64_t n)
{

	WRITE_ONCE(c->count, c->count + n);
}

static bool
pcc_within(int64_t n, int64_t batch)
{

	return n < batch && n > -batch;
}

/*
 * Empty a share that has got too large.  Its owner may not leave before that
 * is done, by whomever: compare relies on it.
 */
static void
pcc_fold(struct percpu_counter *c, long *share)
{

	spin_lock(&c->lock);
	pcc_count_add(c, __atomic_exchange_n(share, 0, __ATOMIC_ACQ_REL));
	spin_unlock(&c->lock);
}

void
xport_pcc_add(struct percpu_counter *c, int64_t n, int32_t batch)
{
	long *share, now;

	if (!pcc_within(n, batch)) {
		spin_lock(&c->lock);
		pcc_count_add(c, n);
		spin_unlock(&c->lock);
		return;
	}
	share = per_cpu_ptr(c->shares, xport_cpu());
	now = __atomic_add_fetch(share, (long)n, __ATOMIC_SEQ_CST);
	if (!pcc_within(now, batch))
		pcc_fold(c, share);
}

void
xport_pcc_set(struct percpu_counter *c, int64_t n)
{
	unsigned int cpu;

	spin_lock(&c->lock);
	for_each_possible_cpu(cpu)
		(void)__atomic_exchange_n(per_cpu_ptr(c->shares, cpu), 0,
		    __ATOMIC_ACQ_REL);
	WRITE_ONCE(c->count, n);
	spin_unlock(&c->lock);
}

int64_t
xport_pcc_read(struct percpu_counter *c)
{
	int64_t n;

	if (sizeof(long) >= sizeof(n))
		return READ_ONCE(c->count);
	spin_lock(&c->lock);
	n = c->count;
	spin_unlock(&c->lock);
	return n;
}

int64_t
xport_pcc_sum(struct percpu_counter *c)
{
	unsigned int cpu;
	int64_t n;

	spin_lock(&c->lock);
	n = c->count;
	for_each_possible_cpu(cpu)
		n += __atomic_load_n(per_cpu_ptr(c->shares, cpu),
		    __ATOMIC_ACQUIRE);
	spin_unlock(&c->lock);
	return n;
}

static int
compare(int64_t a, int64_t b)
{

	return (a > b) - (a < b);
}

/*
 * Add up the shares only if they could make a difference.
 */
int
xport_pcc_compare(struct percpu_counter *c, int64_t n, int32_t batch)
{
	int64_t slack = (int64_t)batch * nr_cpu_ids;
	int64_t count = xport_pcc_read(c);
	int64_t diff;

	if (!__builtin_sub_overflow(count, n, &diff) &&
	    pcc_within(diff, slack + 1))
		count = xport_pcc_sum(c);
	return compare(count, n);
}
