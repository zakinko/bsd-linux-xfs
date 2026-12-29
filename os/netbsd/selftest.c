/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Try out everything in port/os.h.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"
#include "selftest.h"

#include <sys/atomic.h>
#include <sys/callout.h>
#include <sys/cpu.h>
#include <sys/kmem.h>

#include <uvm/uvm.h>

#define ST_THREADS	4
#define MSEC		1000000ULL

volatile unsigned int nb_st_failures;

void
nb_st_fail(const char *file, int line, const char *what)
{

	atomic_inc_uint(&nb_st_failures);
	printf("xfs selftest: FAIL %s:%d: %s\n", file, line, what);
}

/* Run fn in ST_THREADS threads and wait for all of them. */
static void
st_parallel(void (*fn)(void *), void *arg)
{
	os_thread_t t[ST_THREADS];
	int i, n;

	for (n = 0; n < ST_THREADS; n++) {
		if (os_thread_create(&t[n], fn, arg, "xfsst") != 0)
			break;
	}
	ST_CHECK(n == ST_THREADS);
	for (i = 0; i < n; i++)
		os_thread_join(&t[i]);
}

/*
 * Memory.
 */

static bool
st_is_filled(const uint8_t *p, size_t len, uint8_t c)
{
	size_t i;

	for (i = 0; i < len; i++) {
		if (p[i] != c)
			return false;
	}
	return true;
}

static size_t
st_align(size_t size)
{

	if ((size & PAGE_MASK) == 0)
		return PAGE_SIZE;
	return powerof2(size) ? size : 8;
}

static void
st_alloc_one(size_t size, int flags)
{
	const size_t align = st_align(size);
	uint8_t *p;

	p = os_alloc(size, flags | OS_M_ZERO);
	ST_CHECK(p != NULL);
	if (p == NULL)
		return;
	ST_CHECK(((uintptr_t)p & (align - 1)) == 0);
	ST_CHECK(st_is_filled(p, size, 0));
	memset(p, 0xa5, size);
	os_free(p, size);
}

static void
st_alloc(void)
{
	static const size_t odd[] = { 1, 24, 100, 520, 3000, 5000, 70000,
	    3 * PAGE_SIZE, 5 * PAGE_SIZE, 17 * PAGE_SIZE };
	size_t size;
	unsigned int i;

	for (size = 1; size <= 1024 * 1024; size *= 2) {
		st_alloc_one(size, 0);
		st_alloc_one(size, OS_M_NOFS);
		st_alloc_one(size, OS_M_NOSLEEP);
	}
	for (i = 0; i < __arraycount(odd); i++)
		st_alloc_one(odd[i], 0);
}

/*
 * Locks.
 */

struct st_locks {
	os_mutex_t	 mutex;
	os_spin_t	 spin;
	unsigned int	 by_mutex;
	unsigned int	 by_spin;
};

#define ST_ROUNDS	50000

static void
st_lock_thread(void *arg)
{
	struct st_locks *l = arg;
	int i;

	for (i = 0; i < ST_ROUNDS; i++) {
		os_mutex_enter(&l->mutex);
		l->by_mutex++;
		os_mutex_exit(&l->mutex);

		while (!os_spin_tryenter(&l->spin))
			continue;
		l->by_spin++;
		os_spin_exit(&l->spin);

		os_spin_enter(&l->spin);
		l->by_spin++;
		os_spin_exit(&l->spin);
	}
}

static void
st_locks(void)
{
	struct st_locks l = { .by_mutex = 0, .by_spin = 0 };

	os_mutex_init(&l.mutex, "stmutex");
	os_spin_init(&l.spin, "stspin");

	ST_CHECK(os_mutex_tryenter(&l.mutex));
	ST_CHECK(os_mutex_owned(&l.mutex));
	os_mutex_exit(&l.mutex);
	ST_CHECK(!os_mutex_owned(&l.mutex));
	os_spin_enter(&l.spin);
	ST_CHECK(os_spin_owned(&l.spin));
	os_spin_exit(&l.spin);

	st_parallel(st_lock_thread, &l);
	ST_CHECK(l.by_mutex == ST_THREADS * ST_ROUNDS);
	ST_CHECK(l.by_spin == ST_THREADS * ST_ROUNDS * 2);

	os_spin_destroy(&l.spin);
	os_mutex_destroy(&l.mutex);
}

/*
 * Memory goes back with a lock and a condition variable in it that nobody
 * has destroyed, and the next user initializes them again.
 */
struct st_forgotten {
	os_mutex_t	 mutex;
	os_spin_t	 spin;
	os_cv_t		 cv;
};

static void
st_forget(void)
{
	struct st_forgotten *f;
	int i;

	for (i = 0; i < 100; i++) {
		f = os_alloc(sizeof(*f), 0);
		os_mutex_init(&f->mutex, "stforget");
		os_mutex_enter(&f->mutex);
		os_mutex_exit(&f->mutex);
		os_spin_init(&f->spin, "stforget");
		os_cv_init(&f->cv, "stforget");
		os_spin_enter(&f->spin);
		(void)os_cv_timedwait(&f->cv, &f->spin, 1);
		os_spin_exit(&f->spin);
		os_free(f, sizeof(*f));
	}
}

/*
 * Two locks released in the order they were taken.
 */
static void
st_crossed(void)
{
	os_spin_t a, b;

	os_spin_init(&a, "sta");
	os_spin_init(&b, "stb");
	os_spin_enter(&a);
	os_spin_enter(&b);
	ST_CHECK(!os_spin_tryenter(&a));
	os_spin_exit(&a);
	ST_CHECK(!os_spin_owned(&a));
	ST_CHECK(os_spin_owned(&b));
	os_spin_exit(&b);
	NB_ASSERT_SLEEPABLE();
}

/*
 * Condition variables, woken from a callout, which is a soft interrupt.
 */

struct st_cv {
	os_spin_t	 lock;
	os_cv_t		 cv;
	callout_t	 callout;
	void		*mem;
	unsigned int	 fired;
};

#define ST_CV_MEM	3000

static void
st_cv_callout(void *arg)
{
	struct st_cv *c = arg;

	os_spin_enter(&c->lock);
	if (c->mem != NULL)
		os_free(c->mem, ST_CV_MEM);
	c->mem = os_alloc(ST_CV_MEM, OS_M_NOSLEEP);
	c->fired++;
	os_cv_broadcast(&c->cv);
	os_spin_exit(&c->lock);
}

static void
st_cv_timeout(struct st_cv *c, uint64_t nsec)
{
	uint64_t start, took;
	bool woken;

	os_spin_enter(&c->lock);
	start = os_uptime();
	do {
		woken = os_cv_timedwait(&c->cv, &c->lock, nsec);
	} while (woken);
	took = os_uptime() - start;
	ST_CHECK(os_spin_owned(&c->lock));
	os_spin_exit(&c->lock);
	ST_CHECK(took >= nsec);
	ST_CHECK(took < nsec + 5000 * MSEC);
}

static void
st_cv_wakeup(struct st_cv *c)
{
	unsigned int i;

	for (i = 1; i <= 20; i++) {
		callout_schedule(&c->callout, 1);
		os_spin_enter(&c->lock);
		while (c->fired < i) {
			if (i % 3 == 0)
				os_cv_wait(&c->cv, &c->lock);
			else if (i % 3 == 1)
				(void)os_cv_wait_sig(&c->cv, &c->lock);
			else
				(void)os_cv_timedwait(&c->cv, &c->lock,
				    10000 * MSEC);
		}
		ST_CHECK(c->fired == i);
		os_spin_exit(&c->lock);
	}
}

static void
st_cv(void)
{
	struct st_cv *c;

	c = kmem_zalloc(sizeof(*c), KM_SLEEP);
	os_spin_init(&c->lock, "stcv");
	os_cv_init(&c->cv, "stcv");
	callout_init(&c->callout, CALLOUT_MPSAFE);
	callout_setfunc(&c->callout, st_cv_callout, c);

	st_cv_timeout(c, 0);
	st_cv_timeout(c, 1);
	st_cv_timeout(c, 50 * MSEC);
	st_cv_timeout(c, 333 * MSEC);
	st_cv_wakeup(c);

	callout_halt(&c->callout, NULL);
	callout_destroy(&c->callout);
	if (c->mem != NULL)
		os_free(c->mem, ST_CV_MEM);
	os_cv_destroy(&c->cv);
	os_spin_destroy(&c->lock);
	kmem_free(c, sizeof(*c));
}

/*
 * What belongs to a thread.
 */

static void
st_tls_thread(void *arg)
{
	struct os_tls *tls = os_thread_local();
	int i;

	ST_CHECK(tls->flags == 0);
	ST_CHECK(tls->journal_info == NULL);
	ST_CHECK(tls->wait == NULL);
	ST_CHECK(os_cpu() < os_ncpu());
	ST_CHECK(!os_signal_pending());
	ST_CHECK(!os_thread_is_reclaim());

	tls->journal_info = __UNCONST(os_thread_self());
	for (i = 0; i < 100; i++) {
		os_yield();
		ST_CHECK(os_thread_local() == tls);
		ST_CHECK(tls->journal_info == os_thread_self());
	}
}

/*
 * RCU.  Readers follow a pointer that the writer keeps replacing.  The
 * callback spoils an object before it is freed, so a reader that is let down
 * sees it.
 */

#define ST_ALIVE	0x600d600dU
#define ST_DEAD		0xdeaddeadU

struct st_obj {
	struct os_rcu		 rcu;
	volatile unsigned int	 magic;
};

struct st_rcu {
	struct st_obj		*volatile cur;
	volatile bool		 stop;
	volatile unsigned int	 bad;
	volatile unsigned int	 freed;
	callout_t		 callout;
	struct os_rcu		 from_callout;
};

static struct st_rcu st_rcu_state;

static void
st_rcu_free(struct os_rcu *r)
{
	struct st_obj *o = container_of(r, struct st_obj, rcu);

	o->magic = ST_DEAD;
	os_free(o, sizeof(*o));
	atomic_inc_uint(&st_rcu_state.freed);
}

static void
st_rcu_reader(void *arg)
{
	struct st_rcu *s = arg;
	struct st_obj *o;
	int i;

	while (!atomic_load_relaxed(&s->stop)) {
		os_rcu_enter();
		o = atomic_load_consume(&s->cur);
		for (i = 0; i < 200; i++) {
			if (o->magic != ST_ALIVE)
				atomic_inc_uint(&s->bad);
		}
		os_rcu_exit();
		preempt_point();
	}
}

static struct st_obj *
st_rcu_new(void)
{
	struct st_obj *o = os_alloc(sizeof(*o), OS_M_ZERO);

	o->magic = ST_ALIVE;
	return o;
}

#define ST_REPLACED	20000

static void
st_rcu_writer(void *arg)
{
	struct st_rcu *s = arg;
	struct st_obj *old;
	int i;

	for (i = 0; i < ST_REPLACED; i++) {
		old = s->cur;
		atomic_store_release(&s->cur, st_rcu_new());
		if (i % 4000 == 0) {
			os_rcu_synchronize();
			st_rcu_free(&old->rcu);
		} else
			os_rcu_call(&old->rcu, st_rcu_free);
	}
	atomic_store_relaxed(&s->stop, true);
}

static void
st_rcu_counted(struct os_rcu *r)
{

	ST_CHECK(!cpu_softintr_p());
	atomic_inc_uint(&st_rcu_state.freed);
}

static void
st_rcu_callout(void *arg)
{

	os_rcu_call(&st_rcu_state.from_callout, st_rcu_counted);
}

static void
st_rcu(void)
{
	struct st_rcu *s = &st_rcu_state;
	os_thread_t writer;
	int error;

	memset(s, 0, sizeof(*s));
	s->cur = st_rcu_new();
	error = os_thread_create(&writer, st_rcu_writer, s, "xfsstw");
	ST_CHECK(error == 0);
	if (error)
		s->stop = true;
	st_parallel(st_rcu_reader, s);
	if (error == 0)
		os_thread_join(&writer);

	os_rcu_barrier();
	ST_CHECK(s->bad == 0);
	ST_CHECK(s->freed == ST_REPLACED);
	os_free(s->cur, sizeof(*s->cur));

	s->freed = 0;
	callout_init(&s->callout, CALLOUT_MPSAFE);
	callout_reset(&s->callout, 1, st_rcu_callout, NULL);
	ST_WAIT(s->freed == 1);
	callout_halt(&s->callout, NULL);
	callout_destroy(&s->callout);
}

/*
 * Memory pressure, for real: take pages until the system is short of them,
 * and see that we are asked to give them back.
 */

struct st_page {
	struct st_page	*next;
};

struct st_hoard {
	os_spin_t		 lock;
	struct st_page		*head;
	unsigned long		 count;
	volatile unsigned int	 scans;
};

static unsigned long
st_hoard_count(void *arg)
{
	struct st_hoard *h = arg;

	return h->count;
}

static struct st_page *
st_hoard_take(struct st_hoard *h)
{
	struct st_page *p;

	os_spin_enter(&h->lock);
	p = h->head;
	if (p != NULL) {
		h->head = p->next;
		h->count--;
	}
	os_spin_exit(&h->lock);
	return p;
}

static unsigned long
st_hoard_drop(struct st_hoard *h, unsigned long want)
{
	struct st_page *p;
	unsigned long n;

	for (n = 0; n < want; n++) {
		p = st_hoard_take(h);
		if (p == NULL)
			break;
		os_free(p, PAGE_SIZE);
	}
	return n;
}

static unsigned long
st_hoard_scan(void *arg, unsigned long want)
{
	struct st_hoard *h = arg;

	ST_CHECK(os_thread_is_reclaim());
	atomic_inc_uint(&h->scans);
	return st_hoard_drop(h, want);
}

static bool
st_hoard_add(struct st_hoard *h)
{
	struct st_page *p = os_alloc(PAGE_SIZE, OS_M_NOSLEEP);

	if (p == NULL)
		return false;
	os_spin_enter(&h->lock);
	p->next = h->head;
	h->head = p;
	h->count++;
	os_spin_exit(&h->lock);
	return true;
}

static void
st_reclaim(void)
{
	struct st_hoard h = { .head = NULL, .count = 0, .scans = 0 };
	struct os_reclaim *r;
	const unsigned long limit = uvm_availmem(false);
	unsigned long n;

	os_spin_init(&h.lock, "sthoard");

	/* First only the way in: somebody asks, and we are called. */
	for (n = 0; n < 100; n++)
		ST_CHECK(st_hoard_add(&h));
	r = os_reclaim_register("sthoard", st_hoard_count, st_hoard_scan, &h);
	nb_reclaim_kick();
	ST_WAIT(h.count < 100);

	/* An allocation that fails asks as well. */
	h.scans = 0;
	ST_CHECK(os_alloc((size_t)1 << (sizeof(size_t) * NBBY - 4),
	    OS_M_NOSLEEP) == NULL);
	ST_WAIT(h.scans != 0);

	/* Then because there is no more, however much was in other caches. */
	h.scans = 0;
	for (n = 0; h.scans == 0; n++) {
		if (!st_hoard_add(&h))
			break;
	}
	ST_WAIT(h.scans != 0);
	printf("xfs selftest: asked for memory after %lu pages of %lu\n",
	    n, limit);
	os_reclaim_unregister(r);

	h.scans = 0;
	nb_reclaim_kick();
	(void)kpause("xfsst", false, mstohz(100), NULL);
	ST_CHECK(h.scans == 0);

	(void)st_hoard_drop(&h, ULONG_MAX);
	ST_CHECK(h.count == 0);
	os_spin_destroy(&h.lock);
}

/*
 * Time and chance.
 */

static void
st_misc(void)
{
	uint8_t a[32], b[32];
	uint64_t t0, t1;
	uint32_t nsec;
	int64_t sec;
	int i;

	t0 = os_uptime();
	for (i = 0; i < 1000; i++) {
		t1 = os_uptime();
		ST_CHECK(t1 >= t0);
		t0 = t1;
	}
	os_realtime(&sec, &nsec);
	ST_CHECK(sec > 1700000000);
	ST_CHECK(nsec < 1000000000);

	os_random(a, sizeof(a));
	os_random(b, sizeof(b));
	ST_CHECK(memcmp(a, b, sizeof(a)) != 0);
}

int
nb_selftest(const char *device, bool port)
{

	nb_st_failures = 0;
	printf("xfs selftest: start\n");
	st_alloc();
	st_locks();
	st_crossed();
	st_forget();
	st_cv();
	st_parallel(st_tls_thread, NULL);
	st_rcu();
	st_misc();
	if (port)
		nb_st_port();
	if (device != NULL)
		nb_st_block(device);
	st_reclaim();
	printf("xfs selftest: %u failures\n", nb_st_failures);
	return nb_st_failures == 0 ? 0 : EIO;
}
