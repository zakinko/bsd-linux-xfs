/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "sync_test.h"
#include <linux/types.h>
#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/lockref.h>
#include <linux/mutex.h>
#include <linux/refcount.h>
#include <linux/rwsem.h>
#include <linux/sched.h>
#include <linux/semaphore.h>
#include <linux/spinlock.h>

#define LOOPS	20000

static DEFINE_SPINLOCK(static_spin);
static DEFINE_MUTEX(static_mutex);
static unsigned long guarded_spin, guarded_mutex;
static atomic_t counter;
static atomic64_t counter64;

/*
 * Counts with all kinds of operations; also the first use of static locks by
 * many threads at a time.
 */
static void
count_thread(unsigned int n)
{
	unsigned int i;

	(void)n;
	for (i = 0; i < LOOPS; i++) {
		spin_lock(&static_spin);
		assert_spin_locked(&static_spin);
		guarded_spin++;
		spin_unlock(&static_spin);
		mutex_lock(&static_mutex);
		lockdep_assert_held(&static_mutex);
		CHECK(mutex_is_locked(&static_mutex));
		guarded_mutex++;
		mutex_unlock(&static_mutex);
		atomic_inc(&counter);
		CHECK(atomic_inc_return(&counter) > 0);
		atomic_dec(&counter);
		atomic64_add(1LL << 33, &counter64);
	}
}

static void
atomics_values(void)
{
	atomic_t a = ATOMIC_INIT(3);
	atomic64_t w;
	refcount_t r;
	unsigned int u = 5;
	int old = 7;

	CHECK(atomic_add_return(-1, &a) == 2);
	CHECK(!atomic_dec_and_test(&a));
	CHECK(atomic_dec_and_test(&a));
	CHECK(!atomic_inc_not_zero(&a));
	CHECK(atomic_add_unless(&a, 4, 1));
	CHECK(!atomic_add_unless(&a, 4, 4));
	CHECK(!atomic_try_cmpxchg(&a, &old, 9) && old == 4);
	CHECK(atomic_try_cmpxchg(&a, &old, 9) && atomic_read(&a) == 9);
	atomic64_set(&w, -1);
	CHECK(atomic64_add_return(1LL << 40, &w) == (1LL << 40) - 1);
	atomic64_sub(1LL << 40, &w);
	CHECK(atomic64_read(&w) == -1 && atomic64_inc_return(&w) == 0);
	CHECK(xchg(&u, 6) == 5 && u == 6);
	CHECK(cmpxchg(&u, 5, 1) == 6 && u == 6);
	CHECK(cmpxchg(&u, 6, 1) == 6 && u == 1);

	refcount_set(&r, 1);
	refcount_inc(&r);
	CHECK(refcount_read(&r) == 2);
	CHECK(!refcount_dec_and_test(&r));
	CHECK(refcount_dec_and_test(&r));
	CHECK(!refcount_inc_not_zero(&r));
}

void
test_atomics(void)
{

	guarded_spin = guarded_mutex = 0;
	atomic_set(&counter, 0);
	atomic64_set(&counter64, 0);
	atomics_values();
	run_threads(NTHREADS, count_thread);
	CHECK(guarded_spin == NTHREADS * LOOPS);
	CHECK(guarded_mutex == NTHREADS * LOOPS);
	CHECK(atomic_read(&counter) == NTHREADS * LOOPS);
	CHECK(atomic64_read(&counter64) ==
	    ((int64_t)NTHREADS * LOOPS) << 33);
}

/*
 * A read/write semaphore: writers are alone, readers see no half change, and
 * a downgrade lets no writer in between.
 */
static struct rw_semaphore rwsem;
static unsigned long pair[2];
static atomic_t readers, most_readers;

static void
note_reader(void)
{
	int n = atomic_inc_return(&readers);
	int most = atomic_read(&most_readers);

	while (n > most && !atomic_try_cmpxchg(&most_readers, &most, n))
		;
}

static void
rwsem_read_part(void)
{

	rwsem_assert_held(&rwsem);
	note_reader();
	CHECK(pair[0] == pair[1]);
	atomic_dec(&readers);
	up_read(&rwsem);
}

static void
rwsem_write_part(bool downgrade)
{
	unsigned long mine;

	rwsem_assert_held_write(&rwsem);
	CHECK(atomic_read(&readers) == 0);
	mine = ++pair[0];
	pair[1]++;
	if (!downgrade) {
		up_write(&rwsem);
		return;
	}
	downgrade_write(&rwsem);
	CHECK(pair[0] == mine);
	rwsem_read_part();
}

static void
rwsem_thread(unsigned int n)
{
	unsigned int i;

	for (i = 0; i < LOOPS / 4; i++) {
		switch ((i + n) % 6) {
		case 0:
			down_write(&rwsem);
			rwsem_write_part(false);
			break;
		case 1:
			down_write(&rwsem);
			rwsem_write_part(true);
			break;
		case 2:
			if (down_write_trylock(&rwsem))
				rwsem_write_part(false);
			break;
		case 3:
			if (down_read_trylock(&rwsem))
				rwsem_read_part();
			break;
		default:
			down_read(&rwsem);
			rwsem_read_part();
			break;
		}
	}
}

/*
 * A semaphore as xfs_buf uses it: one thread takes it and another gives it
 * back.
 */
static struct semaphore sema, handed_over;
static unsigned long sema_guarded;

static void
sema_thread(unsigned int n)
{
	unsigned int i;

	for (i = 0; i < LOOPS / 4; i++) {
		if (n % 2 == 0) {
			if (i % 3 != 0 || down_trylock(&sema) != 0)
				down(&sema);
			CHECK(sema.count <= 0);
			sema_guarded++;
			up(&handed_over);
		} else {
			down(&handed_over);
			sema_guarded++;
			up(&sema);
		}
	}
}

/*
 * A completion on the stack is gone as soon as the waiter returns.
 */
struct errand {
	struct completion	done;
	int			answer;
};
static struct errand *errand;
static struct semaphore errand_full, errand_empty;

static void
completion_thread(unsigned int n)
{
	struct errand *e;
	unsigned int i;

	for (i = 0; i < LOOPS / 4; i++) {
		if (n == 0) {
			struct errand mine = {
				.done = COMPLETION_INITIALIZER_ONSTACK(
				    mine.done),
			};

			CHECK(!completion_done(&mine.done));
			errand = &mine;
			up(&errand_full);
			wait_for_completion(&mine.done);
			CHECK(mine.answer == 42);
			CHECK(!try_wait_for_completion(&mine.done));
			up(&errand_empty);
		} else {
			down(&errand_full);
			e = errand;
			e->answer = 42;
			complete(&e->done);
			down(&errand_empty);
		}
	}
}

static struct lockref lockref;
static atomic_t undead;

static void
lockref_thread(unsigned int n)
{

	(void)n;
	while (lockref_get_not_dead(&lockref)) {
		if (lockref_put_or_lock(&lockref))
			continue;
		CHECK(lockref.count == 1);
		if (--lockref.count == 0) {
			lockref_mark_dead(&lockref);
			atomic_inc(&undead);
		}
		spin_unlock(&lockref.lock);
	}
}

static void
dec_and_lock_check(void)
{
	atomic_t v = ATOMIC_INIT(2);
	spinlock_t l;

	spin_lock_init(&l);
	CHECK(!atomic_dec_and_lock(&v, &l));
	CHECK(atomic_dec_and_lock(&v, &l));
	assert_spin_locked(&l);
	spin_unlock(&l);
}

void
test_locks(void)
{

	init_rwsem(&rwsem);
	atomic_set(&most_readers, 0);
	run_threads(NTHREADS, rwsem_thread);
	CHECK(!rwsem_is_locked(&rwsem));
	CHECK(pair[0] == pair[1]);

	sema_init(&sema, 1);
	sema_init(&handed_over, 0);
	sema_guarded = 0;
	run_threads(NTHREADS, sema_thread);
	CHECK(sema.count == 1 && handed_over.count == 0);
	CHECK(sema_guarded == NTHREADS * (LOOPS / 4));

	sema_init(&errand_full, 0);
	sema_init(&errand_empty, 0);
	run_threads(2, completion_thread);

	lockref_init(&lockref);
	atomic_set(&undead, 0);
	dec_and_lock_check();
	lockref.count = 0;
	run_threads(NTHREADS, lockref_thread);
	CHECK(atomic_read(&undead) == 1);
	CHECK(lockref_is_dead(&lockref));
}
