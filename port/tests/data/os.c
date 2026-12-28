/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <time.h>

#include <linux/slab.h>
#include "test.h"

char test_log[65536];
int test_log_level;
bool test_nosleep_fails;
int test_fail_in;
long test_allocated;
uint64_t test_uptime;

static __thread int spin_depth;

/*
 * Memory.  Nothing that may sleep is allowed with a spin lock or inside
 * os_rcu_enter.
 */
static int rcu_inside(void);

void *
os_alloc(size_t size, int flags)
{
	size_t align;
	void *p;

	if ((flags & OS_M_NOSLEEP) == 0)
		CHECK(spin_depth == 0 && rcu_inside() == 0);
	else if (test_nosleep_fails)
		return NULL;
	if (test_fail_in > 0 && --test_fail_in == 0)
		return NULL;
	/* To its own size, as os.h promises, and no better than that. */
	align = size <= 4096 && size >= 16 && (size & (size - 1)) == 0 ?
	    size : (size % 4096 == 0 ? 4096 : 16);
	CHECK(posix_memalign(&p, align, size) == 0);
	memset(p, (flags & OS_M_ZERO) != 0 ? 0 : 0xa5, size);
	__atomic_fetch_add(&test_allocated, 1, __ATOMIC_RELAXED);
	return p;
}

void
os_free(void *p, size_t size)
{
	CHECK(p != NULL);
	memset(p, 0x5a, size);
	free(p);
	__atomic_fetch_sub(&test_allocated, 1, __ATOMIC_RELAXED);
}

/* The size goes in front, so that os_free is told the right one. */
#define KMALLOC_HEAD	16

void *
xport_kmalloc(size_t size, gfp_t gfp)
{
	int flags = 0;
	char *p;

	if ((gfp & __GFP_DIRECT_RECLAIM) == 0)
		flags |= OS_M_NOSLEEP;
	if ((gfp & __GFP_ZERO) != 0)
		flags |= OS_M_ZERO;
	p = os_alloc(size + KMALLOC_HEAD, flags);
	if (p == NULL)
		return NULL;
	*(size_t *)(void *)p = size;
	return p + KMALLOC_HEAD;
}

void
xport_kfree(const void *v)
{
	char *p = (char *)(uintptr_t)v;

	if (p == NULL)
		return;
	p -= KMALLOC_HEAD;
	os_free(p, *(size_t *)(void *)p + KMALLOC_HEAD);
}

void
os_spin_init(os_spin_t *s, const char *name)
{
	CHECK(pthread_mutex_init(s, NULL) == 0);
}

void
os_spin_destroy(os_spin_t *s)
{
	CHECK(pthread_mutex_destroy(s) == 0);
}

void
os_spin_enter(os_spin_t *s)
{
	CHECK(pthread_mutex_lock(s) == 0);
	spin_depth++;
}

bool
os_spin_tryenter(os_spin_t *s)
{
	if (pthread_mutex_trylock(s) != 0)
		return false;
	spin_depth++;
	return true;
}

void
os_spin_exit(os_spin_t *s)
{
	spin_depth--;
	CHECK(pthread_mutex_unlock(s) == 0);
}

bool
os_spin_owned(os_spin_t *s)
{
	return spin_depth > 0;
}

/*
 * Readers.  Each thread has a count that is odd while it is inside.  A
 * callback may run once every count that was odd has changed.
 */
#define MAXTHREADS	64

static unsigned int rcu_count[MAXTHREADS];
static int rcu_threads;
static __thread int rcu_self = -1, rcu_depth;
static pthread_mutex_t rcu_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t rcu_run = PTHREAD_MUTEX_INITIALIZER;
static struct os_rcu *rcu_queue;

static int
rcu_inside(void)
{
	return rcu_depth;
}

void
os_rcu_enter(void)
{
	if (rcu_self < 0) {
		rcu_self = __atomic_fetch_add(&rcu_threads, 1,
		    __ATOMIC_SEQ_CST);
		CHECK(rcu_self < MAXTHREADS);
	}
	if (rcu_depth++ == 0)
		__atomic_fetch_add(&rcu_count[rcu_self], 1, __ATOMIC_SEQ_CST);
}

void
os_rcu_exit(void)
{
	CHECK(rcu_depth > 0);
	if (--rcu_depth == 0)
		__atomic_fetch_add(&rcu_count[rcu_self], 1, __ATOMIC_SEQ_CST);
}

void
os_rcu_call(struct os_rcu *r, void (*fn)(struct os_rcu *))
{
	r->fn = fn;
	pthread_mutex_lock(&rcu_lock);
	r->next = rcu_queue;
	rcu_queue = r;
	pthread_mutex_unlock(&rcu_lock);
}

void
os_rcu_synchronize(void)
{
	unsigned int old;
	int i;

	CHECK(rcu_depth == 0);
	for (i = 0; i < MAXTHREADS; i++) {
		old = __atomic_load_n(&rcu_count[i], __ATOMIC_SEQ_CST);
		while ((old & 1) != 0 &&
		    __atomic_load_n(&rcu_count[i], __ATOMIC_SEQ_CST) == old)
			os_yield();
	}
}

/* Callbacks run only here. */
void
os_rcu_barrier(void)
{
	struct os_rcu *r, *next;

	pthread_mutex_lock(&rcu_run);
	pthread_mutex_lock(&rcu_lock);
	r = rcu_queue;
	rcu_queue = NULL;
	pthread_mutex_unlock(&rcu_lock);
	os_rcu_synchronize();
	for (; r != NULL; r = next) {
		next = r->next;
		r->fn(r);
	}
	pthread_mutex_unlock(&rcu_run);
}

void
os_yield(void)
{
	struct timespec ts = { 0, 1000 };

	nanosleep(&ts, NULL);
}

uint64_t
os_uptime(void)
{
	struct timespec ts;

	if (test_uptime != 0)
		return test_uptime;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000 + (uint64_t)ts.tv_nsec;
}

/* The same numbers each time, so that a failure comes back. */
uint64_t
test_rand(uint64_t *state)
{
	uint64_t x = *state;

	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	*state = x;
	return x * 0x2545f4914f6cdd1dULL;
}

void
os_random(void *buf, size_t len)
{
	static uint64_t state = 88172645463325252ULL;
	unsigned char *p = buf;

	while (len-- > 0)
		*p++ = (unsigned char)(test_rand(&state) >> 56);
}

void
test_log_clear(void)
{
	test_log[0] = '\0';
	test_log_level = -1;
}

void
os_vlog(int level, const char *fmt, va_list ap)
{
	size_t n = strlen(test_log);

	vsnprintf(test_log + n, sizeof(test_log) - n, fmt, ap);
	test_log_level = level;
}

void
os_panic(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	abort();
}

void
os_backtrace(void)
{
}
