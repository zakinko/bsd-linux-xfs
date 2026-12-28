/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SPINLOCK_H_
#define _PORT_LINUX_SPINLOCK_H_

#include "os.h"
#include <linux/types.h>
#include <linux/compiler.h>
#include <linux/atomic.h>
#include <linux/lockdep.h>
#include <linux/preempt.h>

/*
 * See os_spin_t.  os.h has no static initialiser for one, so "state" says
 * whether it has been set up; DEFINE_SPINLOCK leaves that to the first
 * spin_lock, which must therefore come from a thread that holds no other:
 * it may have to let another thread finish setting it up.
 *
 * Linux has no function that destroys a spin lock, and XFS frees memory that
 * has them in it.  os_spin_t has to put up with that.
 */
typedef struct spinlock {
	os_spin_t	os;
	unsigned int	state;
} spinlock_t;

#define XPORT_SPIN_NEW		0
#define XPORT_SPIN_READY	1
#define XPORT_SPIN_BUSY		2

#define DEFINE_SPINLOCK(name)	spinlock_t name = { .state = XPORT_SPIN_NEW }

void	 xport_spin_init(spinlock_t *);
void	 xport_spin_init_once(spinlock_t *);
bool	 xport_dec_and_lock(atomic_t *, spinlock_t *);
void	 xport_spin_not_held(const char *, const char *, int)
	    __attribute__((__noreturn__));

static inline void
xport_spin_check(spinlock_t *l)
{
	if (unlikely(smp_load_acquire(&l->state) != XPORT_SPIN_READY))
		xport_spin_init_once(l);
}

static inline void
xport_spin_lock(spinlock_t *l)
{
	xport_spin_check(l);
	os_spin_enter(&l->os);
}

static inline bool
xport_spin_trylock(spinlock_t *l)
{
	xport_spin_check(l);
	return os_spin_tryenter(&l->os);
}

static inline void
xport_spin_unlock(spinlock_t *l)
{
	os_spin_exit(&l->os);
}

#undef spin_lock_init
#undef spin_lock
#undef spin_trylock
#undef spin_unlock
#define spin_lock_init(l)	xport_spin_init(l)
#define spin_lock(l)		xport_spin_lock(l)
#define spin_trylock(l)		xport_spin_trylock(l)
#define spin_unlock(l)		xport_spin_unlock(l)

/* os_spin_enter keeps completions out by itself. */
#define spin_lock_irqsave(l, f)		do { (f) = 0; spin_lock(l); } while (0)
#define spin_unlock_irqrestore(l, f)	do { (void)(f); spin_unlock(l); } while (0)

#define assert_spin_locked(l)	do {					\
	if (unlikely(!os_spin_owned(&(l)->os)))				\
		xport_spin_not_held(#l, __FILE__, __LINE__);		\
} while (0)

/* Drop the count, and if that made it zero return with the lock held. */
#define atomic_dec_and_lock(v, l)	xport_dec_and_lock(v, l)

#define cond_resched_lock(l)	do {					\
	spin_unlock(l);							\
	os_yield();							\
	spin_lock(l);							\
} while (0)

#endif /* _PORT_LINUX_SPINLOCK_H_ */
