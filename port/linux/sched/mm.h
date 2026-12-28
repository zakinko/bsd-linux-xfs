/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SCHED_MM_H_
#define _PORT_LINUX_SCHED_MM_H_

#include <linux/sched.h>
#include <linux/gfp.h>

/*
 * Between save and restore every allocation the thread makes is treated as
 * GFP_NOFS.
 */
static inline unsigned int
xport_flag_save(unsigned int flag)
{
	struct task_struct *t = current;
	unsigned int old = t->flags & flag;

	t->flags |= flag;
	return old;
}

static inline void
xport_flag_restore(unsigned int flag, unsigned int old)
{
	struct task_struct *t = current;

	t->flags = (t->flags & ~flag) | old;
}

#define memalloc_nofs_save()		xport_flag_save(PF_MEMALLOC_NOFS)
#define memalloc_nofs_restore(f)	xport_flag_restore(PF_MEMALLOC_NOFS, f)
#define memalloc_noreclaim_save()	xport_flag_save(PF_MEMALLOC)
#define memalloc_noreclaim_restore(f)	xport_flag_restore(PF_MEMALLOC, f)

/* Before trying again what there was no memory for. */
#define memalloc_retry_wait(gfp)	((void)(gfp), xport_memory_wait())
void	 xport_memory_wait(void);

#endif /* _PORT_LINUX_SCHED_MM_H_ */
