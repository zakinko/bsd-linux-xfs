/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <sys/time.h>

#include <sched.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "os.h"
#include "os_user.h"

#define PAGE_BYTES	((size_t)1 << OS_PAGE_SHIFT)
#define NSEC_PER_SEC	1000000000ULL

/*
 * What there is to know of a thread.
 */
struct self {
	struct os_tls	 tls;
	unsigned int	 number;
	unsigned int	 spins;		/* spin locks held */
	unsigned int	 rcu_depth;
	unsigned int	 rcu_side;
	bool		 completion;
	bool		 nosleep;
	bool		 reclaim;
};

static pthread_key_t self_key;
static pthread_once_t self_once = PTHREAD_ONCE_INIT;
static __thread struct self *self_cache;

static void
check(int error, const char *what)
{

	if (error != 0)
		os_panic("%s: %s", what, strerror(error));
}

static void
self_free(void *arg)
{
	struct self *me = arg;

	/* xport_thread_exit may want os_thread_local. */
	self_cache = me;
	if (me->tls.wait != NULL)
		xport_thread_exit(&me->tls);
	self_cache = NULL;
	free(me);
}

static void
self_init(void)
{

	check(pthread_key_create(&self_key, self_free), "pthread_key_create");
}

static struct self *
self_make(void)
{
	static unsigned int last;
	struct self *me = calloc(1, sizeof(*me));

	if (me == NULL)
		abort();
	check(pthread_once(&self_once, self_init), "pthread_once");
	me->number = __atomic_fetch_add(&last, 1, __ATOMIC_RELAXED);
	check(pthread_setspecific(self_key, me), "pthread_setspecific");
	self_cache = me;
	return me;
}

static struct self *
self(void)
{

	return self_cache != NULL ? self_cache : self_make();
}

void
os_user_set_completion(bool on)
{

	self()->completion = on;
}

void
os_user_set_reclaim(bool on)
{

	self()->nosleep = on;
	self()->reclaim = on;
}

/* All but what os_user_set_reclaim forbids. */
void
os_user_may_submit(const char *what)
{
	const struct self *me = self();

	if (me->completion)
		os_panic("%s in completion context", what);
	if (me->spins != 0)
		os_panic("%s with %u spin locks held", what, me->spins);
	if (me->rcu_depth != 0)
		os_panic("%s inside os_rcu_enter", what);
}

void
os_user_may_sleep(const char *what)
{

	if (self()->nosleep)
		os_panic("%s in the thread that frees memory", what);
	os_user_may_submit(what);
}

/*
 * Memory.
 */

static unsigned int allocs_to_fail;
static size_t allocated;

void
os_user_fail_allocs(unsigned int n)
{

	__atomic_store_n(&allocs_to_fail, n, __ATOMIC_RELAXED);
}

size_t
os_user_allocated(void)
{

	return __atomic_load_n(&allocated, __ATOMIC_RELAXED);
}

static bool
alloc_must_fail(void)
{
	unsigned int n = __atomic_load_n(&allocs_to_fail, __ATOMIC_RELAXED);

	while (n != 0)
		if (__atomic_compare_exchange_n(&allocs_to_fail, &n, n - 1,
		    false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
			return true;
	return false;
}

static size_t
alloc_align(size_t size)
{

	if (size % PAGE_BYTES == 0)
		return PAGE_BYTES;
	if (size < PAGE_BYTES && (size & (size - 1)) == 0 &&
	    size > sizeof(void *))
		return size;
	return 16;
}

void *
os_alloc(size_t size, int flags)
{
	void *p;

	if (!(flags & OS_M_NOSLEEP))
		os_user_may_sleep("os_alloc");
	if (size == 0)
		os_panic("os_alloc of nothing");
	if (alloc_must_fail() || posix_memalign(&p, alloc_align(size), size))
		return NULL;
	/* Nobody may count on what is in it. */
	memset(p, flags & OS_M_ZERO ? 0 : 0xa5, size);
	(void)__atomic_fetch_add(&allocated, size, __ATOMIC_RELAXED);
	return p;
}

void
os_free(void *p, size_t size)
{

	memset(p, 0x5a, size);
	__asm__ __volatile__("" : : "r" (p) : "memory");
	(void)__atomic_fetch_sub(&allocated, size, __ATOMIC_RELAXED);
	free(p);
}

/*
 * Mutexes and spin locks.  A spin lock is a mutex, but its holder is counted.
 */

static void
lock_took(os_mutex_t *m)
{

	__atomic_store_n(&m->owner, self(), __ATOMIC_RELAXED);
}

static void
lock_gives(os_mutex_t *m)
{

	if (!os_mutex_owned(m))
		os_panic("%p released by a thread that does not hold it",
		    (void *)m);
	__atomic_store_n(&m->owner, NULL, __ATOMIC_RELAXED);
}

static void
lock_enter(os_mutex_t *m)
{

	if (os_mutex_owned(m))
		os_panic("%p taken twice by one thread", (void *)m);
	check(pthread_mutex_lock(&m->lock), "pthread_mutex_lock");
	lock_took(m);
}

static bool
lock_tryenter(os_mutex_t *m)
{

	if (pthread_mutex_trylock(&m->lock) != 0)
		return false;
	lock_took(m);
	return true;
}

static void
lock_exit(os_mutex_t *m)
{

	lock_gives(m);
	check(pthread_mutex_unlock(&m->lock), "pthread_mutex_unlock");
}

void
os_mutex_init(os_mutex_t *m, const char *name)
{

	(void)name;
	check(pthread_mutex_init(&m->lock, NULL), "pthread_mutex_init");
	__atomic_store_n(&m->owner, NULL, __ATOMIC_RELAXED);
}

void
os_mutex_destroy(os_mutex_t *m)
{

	check(pthread_mutex_destroy(&m->lock), "pthread_mutex_destroy");
}

void
os_mutex_enter(os_mutex_t *m)
{

	os_user_may_sleep("os_mutex_enter");
	lock_enter(m);
}

bool
os_mutex_tryenter(os_mutex_t *m)
{

	return lock_tryenter(m);
}

void
os_mutex_exit(os_mutex_t *m)
{

	lock_exit(m);
}

bool
os_mutex_owned(os_mutex_t *m)
{

	return __atomic_load_n(&m->owner, __ATOMIC_RELAXED) == self();
}

void
os_spin_init(os_spin_t *s, const char *name)
{

	os_mutex_init(s, name);
}

void
os_spin_destroy(os_spin_t *s)
{

	os_mutex_destroy(s);
}

void
os_spin_enter(os_spin_t *s)
{

	lock_enter(s);
	self()->spins++;
}

bool
os_spin_tryenter(os_spin_t *s)
{

	if (!lock_tryenter(s))
		return false;
	self()->spins++;
	return true;
}

void
os_spin_exit(os_spin_t *s)
{

	self()->spins--;
	lock_exit(s);
}

bool
os_spin_owned(os_spin_t *s)
{

	return os_mutex_owned(s);
}

/*
 * Condition variables.  The spin lock waited with must be the only one held.
 */

static void
cv_before(os_spin_t *s)
{

	self()->spins--;
	os_user_may_sleep("os_cv_wait");
	lock_gives(s);
}

static void
cv_after(os_spin_t *s)
{

	lock_took(s);
	self()->spins++;
}

void
os_cv_init(os_cv_t *cv, const char *name)
{

	(void)name;
	check(pthread_cond_init(cv, NULL), "pthread_cond_init");
}

void
os_cv_destroy(os_cv_t *cv)
{

	check(pthread_cond_destroy(cv), "pthread_cond_destroy");
}

void
os_cv_wait(os_cv_t *cv, os_spin_t *s)
{

	cv_before(s);
	check(pthread_cond_wait(cv, &s->lock), "pthread_cond_wait");
	cv_after(s);
}

/*
 * POSIX waits until a time of day.  macOS has no other clock to offer, and
 * setting the clock back makes a wait long, not wrong; so wait for a second
 * at most and see by os_uptime how much is left.
 */
bool
os_cv_timedwait(os_cv_t *cv, os_spin_t *s, uint64_t nsec)
{
	uint64_t slice = nsec < NSEC_PER_SEC ? nsec : NSEC_PER_SEC;
	uint64_t start = os_uptime();
	struct timespec ts;
	int error;

	check(clock_gettime(CLOCK_REALTIME, &ts), "clock_gettime");
	slice += (uint64_t)ts.tv_nsec;
	ts.tv_sec += (time_t)(slice / NSEC_PER_SEC);
	ts.tv_nsec = (long)(slice % NSEC_PER_SEC);
	cv_before(s);
	error = pthread_cond_timedwait(cv, &s->lock, &ts);
	cv_after(s);
	if (error != ETIMEDOUT)
		check(error, "pthread_cond_timedwait");
	return error == 0 || os_uptime() - start < nsec;
}

/*
 * A signal does not end pthread_cond_wait, so look for one now and then.
 */
bool
os_cv_wait_sig(os_cv_t *cv, os_spin_t *s)
{

	if (os_signal_pending())
		return false;
	(void)os_cv_timedwait(cv, s, NSEC_PER_SEC / 20);
	return !os_signal_pending();
}

void
os_cv_signal(os_cv_t *cv)
{

	check(pthread_cond_signal(cv), "pthread_cond_signal");
}

void
os_cv_broadcast(os_cv_t *cv)
{

	check(pthread_cond_broadcast(cv), "pthread_cond_broadcast");
}

/*
 * Threads.
 */

struct thread_start {
	void	(*fn)(void *);
	void	*arg;
};

static void *
thread_main(void *p)
{
	struct thread_start start = *(struct thread_start *)p;

	free(p);
	start.fn(start.arg);
	return NULL;
}

int
os_thread_create(os_thread_t *t, void (*fn)(void *), void *arg,
    const char *name)
{
	struct thread_start *start = malloc(sizeof(*start));
	int error;

	(void)name;
	if (start == NULL)
		return ENOMEM;
	start->fn = fn;
	start->arg = arg;
	error = pthread_create(t, NULL, thread_main, start);
	if (error != 0)
		free(start);
	return error;
}

void
os_thread_join(os_thread_t *t)
{

	os_user_may_sleep("os_thread_join");
	check(pthread_join(*t, NULL), "pthread_join");
}

const void *
os_thread_self(void)
{

	return self();
}

struct os_tls *
os_thread_local(void)
{

	return &self()->tls;
}

bool
os_thread_is_reclaim(void)
{

	return self()->reclaim;
}

/*
 * A signal counts as pending while the thread has it blocked.  One that is
 * not blocked has been dealt with before anybody can ask.
 */
bool
os_signal_pending(void)
{
	static const int asked[] = { SIGHUP, SIGINT, SIGTERM, SIGUSR1 };
	sigset_t set;
	size_t i;

	if (sigpending(&set) != 0)
		return false;
	for (i = 0; i < sizeof(asked) / sizeof(asked[0]); i++)
		if (sigismember(&set, asked[i]) == 1)
			return true;
	return false;
}

bool
os_signal_fatal(void)
{
	sigset_t set;

	return sigpending(&set) == 0 && sigismember(&set, SIGTERM) == 1;
}

void
os_yield(void)
{

	os_user_may_sleep("os_yield");
	(void)sched_yield();
}

unsigned int
os_ncpu(void)
{
	long n = sysconf(_SC_NPROCESSORS_ONLN);

	return n > 0 ? (unsigned int)n : 1;
}

/*
 * There is no portable way to ask, and it is only a hint.
 */
unsigned int
os_cpu(void)
{
	static unsigned int ncpu;
	unsigned int n = __atomic_load_n(&ncpu, __ATOMIC_RELAXED);

	if (n == 0) {
		n = os_ncpu();
		__atomic_store_n(&ncpu, n, __ATOMIC_RELAXED);
	}
	return self()->number % n;
}

/*
 * RCU.  A reader counts itself on one of two sides.  To wait for the readers,
 * send new ones to the other side and wait until this one is empty, and do
 * that for both: a reader may have picked its side long before it counted
 * itself there.
 *
 * Both parties change or read the counts with __ATOMIC_SEQ_CST and a fence, so
 * that either the waiter sees the reader's count or the reader sees what was
 * done before the wait.
 */

#define RCU_SLOTS	64

static struct {
	unsigned long	count;
	char		pad[64 - sizeof(unsigned long)];
} rcu_readers[2][RCU_SLOTS];

static unsigned int rcu_side;
static pthread_mutex_t rcu_sync_lock = PTHREAD_MUTEX_INITIALIZER;

static pthread_mutex_t rcu_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t rcu_work_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t rcu_done_cv = PTHREAD_COND_INITIALIZER;
static struct os_rcu *rcu_first, *rcu_last;
static uint64_t rcu_called, rcu_finished;
static pthread_once_t rcu_once = PTHREAD_ONCE_INIT;

static void
rcu_fence(void)
{
#if !defined(__SANITIZE_THREAD__)
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

void
os_rcu_enter(void)
{
	struct self *me = self();

	if (me->rcu_depth++ != 0)
		return;
	me->rcu_side = __atomic_load_n(&rcu_side, __ATOMIC_RELAXED);
	(void)__atomic_fetch_add(
	    &rcu_readers[me->rcu_side][me->number % RCU_SLOTS].count, 1,
	    __ATOMIC_SEQ_CST);
	rcu_fence();
}

void
os_rcu_exit(void)
{
	struct self *me = self();

	if (me->rcu_depth == 0)
		os_panic("os_rcu_exit without os_rcu_enter");
	if (--me->rcu_depth != 0)
		return;
	(void)__atomic_fetch_sub(
	    &rcu_readers[me->rcu_side][me->number % RCU_SLOTS].count, 1,
	    __ATOMIC_SEQ_CST);
}

static void
rcu_wait_side(unsigned int side)
{
	unsigned int i;

	for (i = 0; i < RCU_SLOTS; i++)
		while (__atomic_load_n(&rcu_readers[side][i].count,
		    __ATOMIC_SEQ_CST) != 0)
			(void)usleep(50);
}

void
os_rcu_synchronize(void)
{
	unsigned int side, i;

	os_user_may_sleep("os_rcu_synchronize");
	check(pthread_mutex_lock(&rcu_sync_lock), "pthread_mutex_lock");
	for (i = 0; i < 2; i++) {
		side = __atomic_load_n(&rcu_side, __ATOMIC_RELAXED);
		__atomic_store_n(&rcu_side, side ^ 1, __ATOMIC_SEQ_CST);
		rcu_fence();
		rcu_wait_side(side);
	}
	check(pthread_mutex_unlock(&rcu_sync_lock), "pthread_mutex_unlock");
}

static unsigned long
rcu_run(struct os_rcu *r)
{
	struct os_rcu *next;
	unsigned long n = 0;

	for (; r != NULL; r = next, n++) {
		next = r->next;
		r->fn(r);
	}
	return n;
}

static void *
rcu_main(void *arg)
{
	struct os_rcu *batch;
	unsigned long n;

	(void)arg;
	check(pthread_mutex_lock(&rcu_lock), "pthread_mutex_lock");
	for (;;) {
		while (rcu_first == NULL)
			check(pthread_cond_wait(&rcu_work_cv, &rcu_lock),
			    "pthread_cond_wait");
		batch = rcu_first;
		rcu_first = rcu_last = NULL;
		check(pthread_mutex_unlock(&rcu_lock), "pthread_mutex_unlock");

		os_rcu_synchronize();
		n = rcu_run(batch);

		check(pthread_mutex_lock(&rcu_lock), "pthread_mutex_lock");
		rcu_finished += n;
		check(pthread_cond_broadcast(&rcu_done_cv),
		    "pthread_cond_broadcast");
	}
	return NULL;
}

/*
 * This thread is never joined; it goes with the process.
 */
static void
rcu_start(void)
{
	pthread_t t;

	check(pthread_create(&t, NULL, rcu_main, NULL), "pthread_create");
	check(pthread_detach(t), "pthread_detach");
}

void
os_rcu_call(struct os_rcu *r, void (*fn)(struct os_rcu *))
{

	check(pthread_once(&rcu_once, rcu_start), "pthread_once");
	r->next = NULL;
	r->fn = fn;
	check(pthread_mutex_lock(&rcu_lock), "pthread_mutex_lock");
	if (rcu_last != NULL)
		rcu_last->next = r;
	else
		rcu_first = r;
	rcu_last = r;
	rcu_called++;
	check(pthread_cond_signal(&rcu_work_cv), "pthread_cond_signal");
	check(pthread_mutex_unlock(&rcu_lock), "pthread_mutex_unlock");
}

void
os_rcu_barrier(void)
{
	uint64_t called;

	os_user_may_sleep("os_rcu_barrier");
	check(pthread_mutex_lock(&rcu_lock), "pthread_mutex_lock");
	called = rcu_called;
	while (rcu_finished < called)
		check(pthread_cond_wait(&rcu_done_cv, &rcu_lock),
		    "pthread_cond_wait");
	check(pthread_mutex_unlock(&rcu_lock), "pthread_mutex_unlock");
}

/*
 * Memory pressure, which here is whatever os_user_reclaim is told.
 */
struct os_reclaim {
	struct os_reclaim *next;
	unsigned long	(*count)(void *);
	unsigned long	(*scan)(void *, unsigned long);
	void		*arg;
};

static struct os_reclaim *reclaims;
static pthread_mutex_t reclaim_lock = PTHREAD_MUTEX_INITIALIZER;

struct os_reclaim *
os_reclaim_register(const char *name, unsigned long (*count)(void *),
    unsigned long (*scan)(void *, unsigned long), void *arg)
{
	struct os_reclaim *r = calloc(1, sizeof(*r));

	(void)name;
	if (r == NULL)
		return NULL;
	r->count = count;
	r->scan = scan;
	r->arg = arg;
	check(pthread_mutex_lock(&reclaim_lock), "pthread_mutex_lock");
	r->next = reclaims;
	reclaims = r;
	check(pthread_mutex_unlock(&reclaim_lock), "pthread_mutex_unlock");
	return r;
}

/*
 * The lock is held while the callbacks run, so none runs after this.
 */
void
os_reclaim_unregister(struct os_reclaim *r)
{
	struct os_reclaim **rp;

	check(pthread_mutex_lock(&reclaim_lock), "pthread_mutex_lock");
	for (rp = &reclaims; *rp != r; rp = &(*rp)->next)
		;
	*rp = r->next;
	check(pthread_mutex_unlock(&reclaim_lock), "pthread_mutex_unlock");
	free(r);
}

unsigned long
os_user_reclaim(unsigned long want)
{
	struct self *me = self();
	struct os_reclaim *r;
	unsigned long freed = 0;

	check(pthread_mutex_lock(&reclaim_lock), "pthread_mutex_lock");
	me->reclaim = true;
	for (r = reclaims; r != NULL; r = r->next)
		if (r->count(r->arg) != 0)
			freed += r->scan(r->arg, want);
	me->reclaim = false;
	check(pthread_mutex_unlock(&reclaim_lock), "pthread_mutex_unlock");
	return freed;
}

/*
 * Time and chance.
 */

uint64_t
os_uptime(void)
{
	struct timespec ts;

	check(clock_gettime(CLOCK_MONOTONIC, &ts), "clock_gettime");
	return (uint64_t)ts.tv_sec * NSEC_PER_SEC + (uint64_t)ts.tv_nsec;
}

void
os_realtime(int64_t *sec, uint32_t *nsec)
{
	struct timespec ts;

	check(clock_gettime(CLOCK_REALTIME, &ts), "clock_gettime");
	*sec = ts.tv_sec;
	*nsec = (uint32_t)ts.tv_nsec;
}

void
os_random(void *buf, size_t len)
{
	FILE *f = fopen("/dev/urandom", "rb");

	if (f == NULL || fread(buf, 1, len, f) != len)
		os_panic("cannot read /dev/urandom");
	(void)fclose(f);
}

/*
 * Reporting.
 */

void
os_vlog(int level, const char *fmt, va_list ap)
{
	char line[1024];
	size_t len;

	(void)vsnprintf(line, sizeof(line), fmt, ap);
	len = strlen(line);
	(void)fprintf(stderr, "<%d>%s%s", level, line,
	    len > 0 && line[len - 1] == '\n' ? "" : "\n");
}

void
os_panic(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	(void)fputs("panic: ", stderr);
	(void)vfprintf(stderr, fmt, ap);
	(void)fputc('\n', stderr);
	va_end(ap);
	abort();
}

/*
 * abort leaves a core with all of them, and a debugger shows any other time.
 */
void
os_backtrace(void)
{

	(void)fputs("(no backtrace)\n", stderr);
}
