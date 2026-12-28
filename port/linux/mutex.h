/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_MUTEX_H_
#define _PORT_LINUX_MUTEX_H_

#include "os.h"
#include <linux/compiler.h>
#include <linux/spinlock.h>

/* As with spin locks, DEFINE_MUTEX leaves the setting up to the first use. */
struct mutex {
	os_mutex_t	os;
	unsigned int	state;		/* XPORT_SPIN_* */
	unsigned int	locked;
};

#undef mutex_init
#undef mutex_destroy
#undef mutex_lock
#undef mutex_trylock
#undef mutex_unlock
#define DEFINE_MUTEX(name)	struct mutex name = { .state = 0 }
#define mutex_init(m)		xport_mutex_init(m)
#define mutex_destroy(m)	xport_mutex_destroy(m)
#define mutex_lock(m)		xport_mutex_lock(m)
#define mutex_lock_nested(m, s)	((void)(s), xport_mutex_lock(m))
#define mutex_trylock(m)	xport_mutex_trylock(m)
#define mutex_unlock(m)		xport_mutex_unlock(m)
#define mutex_is_locked(m)	(READ_ONCE((m)->locked) != 0)

void	 xport_mutex_init(struct mutex *);
void	 xport_mutex_destroy(struct mutex *);
void	 xport_mutex_lock(struct mutex *);
int	 xport_mutex_trylock(struct mutex *);	/* 1 if taken */
void	 xport_mutex_unlock(struct mutex *);

#endif /* _PORT_LINUX_MUTEX_H_ */
