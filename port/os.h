/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What an operating system has to supply for XFS to run on it.
 *
 * Everything under port/ is written in terms of this file and nothing else.
 * An operating system supplies os/<name>/os_dep.h, which defines the types
 * marked "opaque" below and may define any of the functions as inlines or
 * macros, and os/<name>/os_*.c for the rest.
 *
 * Block I/O, inodes and the page cache are not here; see os_block.h and
 * os_vfs.h.
 *
 * Contexts.  "Thread" means the caller may sleep.  "Completion" means the
 * context in which the system reports the end of an I/O, which may be an
 * interrupt: it must not sleep.  A function is for threads only unless it
 * says otherwise.
 */

#ifndef _PORT_OS_H_
#define _PORT_OS_H_

/*
 * Must provide the C99 fixed width integers, size_t, ssize_t, bool, NULL,
 * va_list, offsetof, the mem* and str* functions, snprintf and vsnprintf,
 * the errno values, and OS_PAGE_SHIFT as a compile time constant.
 *
 * Opaque types: os_mutex_t, os_spin_t, os_cv_t and os_thread_t.
 */
#include "os_dep.h"

/*
 * Memory.  All of it is aligned for any type, and to its own size where the
 * size is a power of two no larger than a page.  A size of a whole number of
 * pages gives memory aligned to a page.
 *
 * OS_M_NOSLEEP: do not sleep; NULL is an ordinary answer.
 * OS_M_NOFS:    may sleep, but must not wait for a file system to write
 *               anything back.  Used with transactions open.
 * OS_M_ZERO:    clear it.
 *
 * Without OS_M_NOSLEEP the call may still return NULL for a large size.
 */
#define OS_M_NOSLEEP	0x01
#define OS_M_NOFS	0x02
#define OS_M_ZERO	0x04

void	*os_alloc(size_t size, int flags);
void	 os_free(void *p, size_t size);		/* completion too */

/*
 * Mutex.  Released by the thread that took it.  May be held across a sleep.
 */
void	 os_mutex_init(os_mutex_t *m, const char *name);
void	 os_mutex_destroy(os_mutex_t *m);
void	 os_mutex_enter(os_mutex_t *m);
bool	 os_mutex_tryenter(os_mutex_t *m);
void	 os_mutex_exit(os_mutex_t *m);
bool	 os_mutex_owned(os_mutex_t *m);		/* for assertions only */

/*
 * Spin lock.  May be taken in completion context, and holding one shuts
 * completions out on this CPU.  The holder does not sleep.
 *
 * Linux has nothing to undo an init, so memory with a lock in it, also on the
 * stack, is freed and used again without a call of os_spin_destroy.  The same
 * goes for mutexes and condition variables: none of them may be on a list, or
 * own memory.
 */
void	 os_spin_init(os_spin_t *s, const char *name);
void	 os_spin_destroy(os_spin_t *s);
void	 os_spin_enter(os_spin_t *s);
bool	 os_spin_tryenter(os_spin_t *s);
void	 os_spin_exit(os_spin_t *s);
bool	 os_spin_owned(os_spin_t *s);		/* for assertions only */

/*
 * Condition variable, always used with a spin lock.  The wait releases the
 * lock and has it again on return.  Wakeups may be spurious.  Signal and
 * broadcast may be called in completion context.
 *
 * os_cv_timedwait returns false if the time ran out.  It waits for a tick of
 * the clock at least, however short the time.  os_cv_wait_sig returns false if
 * a signal is pending for the thread.
 *
 * The name of a condition variable, a mutex or a spin lock is not copied and
 * has to stay for as long as the thing itself.
 */
void	 os_cv_init(os_cv_t *cv, const char *name);
void	 os_cv_destroy(os_cv_t *cv);
void	 os_cv_wait(os_cv_t *cv, os_spin_t *s);
bool	 os_cv_timedwait(os_cv_t *cv, os_spin_t *s, uint64_t nsec);
bool	 os_cv_wait_sig(os_cv_t *cv, os_spin_t *s);
void	 os_cv_signal(os_cv_t *cv);
void	 os_cv_broadcast(os_cv_t *cv);

/*
 * Threads.  os_thread_self identifies the caller and is never NULL.
 * os_thread_local points at a word that belongs to the calling thread, is
 * zero to begin with, and is only for port/: it holds what Linux keeps in
 * current->flags and current->journal_info.  It may have to be allocated when
 * a thread first asks for it, so that call may sleep.
 */
struct os_tls {
	unsigned int	 flags;
	void		*journal_info;
	void		*wait;
};

/*
 * The system calls this when a thread ends whose os_tls has a "wait" that is
 * not NULL.
 */
void	 xport_thread_exit(struct os_tls *);

int	 os_thread_create(os_thread_t *t, void (*fn)(void *), void *arg,
	    const char *name);
void	 os_thread_join(os_thread_t *t);
const void *os_thread_self(void);
struct os_tls *os_thread_local(void);
bool	 os_thread_is_reclaim(void);	/* the one that frees up memory */
bool	 os_signal_pending(void);
bool	 os_signal_fatal(void);		/* one that will end the process */
void	 os_yield(void);
unsigned int os_ncpu(void);
unsigned int os_cpu(void);		/* a hint; less than os_ncpu() */

/*
 * Readers that take no lock.  os_rcu_call runs fn in thread context once
 * every reader that was inside when it was called has left.  Readers do not
 * sleep, and may enter again while inside.  os_rcu_call may be called in
 * completion context.
 */
struct os_rcu {
	struct os_rcu	 *next;
	void		(*fn)(struct os_rcu *);
};

void	 os_rcu_enter(void);
void	 os_rcu_exit(void);
void	 os_rcu_call(struct os_rcu *r, void (*fn)(struct os_rcu *));
void	 os_rcu_synchronize(void);
void	 os_rcu_barrier(void);		/* wait for every os_rcu_call made */

/*
 * Memory pressure.  The callback is asked to give back about "want" objects
 * and returns how many it did.  It is called in thread context.
 */
struct os_reclaim;

struct os_reclaim *os_reclaim_register(const char *name,
	    unsigned long (*count)(void *),
	    unsigned long (*scan)(void *, unsigned long want), void *arg);
void	 os_reclaim_unregister(struct os_reclaim *r);

/*
 * Time and chance.  os_uptime never goes back.
 */
uint64_t os_uptime(void);		/* nanoseconds, completion too */
void	 os_realtime(int64_t *sec, uint32_t *nsec);
void	 os_random(void *buf, size_t len);

/*
 * Reporting.  Any context.  level is 0 (emergency) to 7 (debug).  What
 * os_vlog gets is one whole line, ending in a newline.
 */
void	 os_vlog(int level, const char *fmt, va_list ap);
void	 os_panic(const char *fmt, ...) __attribute__((__noreturn__,
	    __format__(__printf__, 1, 2)));
void	 os_backtrace(void);

/*
 * Optional.  os_dep.h may define OS_HAS_CRC32C and supply os_crc32c, if the
 * system can compute CRC32c faster than port/crc32c.c, and OS_HAS_SYMBOL and
 * os_symbol, which writes the name of a code address into buf.
 */
#ifdef OS_HAS_CRC32C
uint32_t os_crc32c(uint32_t crc, const void *p, size_t len);
#endif
#ifdef OS_HAS_SYMBOL
void	 os_symbol(const void *addr, char *buf, size_t size);
#endif

#endif /* _PORT_OS_H_ */
