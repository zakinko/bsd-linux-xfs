/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What a userland program can do beside what os.h and os_block.h have.
 */

#ifndef _OS_USER_OS_USER_H_
#define _OS_USER_OS_USER_H_

#include "os_block.h"

/*
 * A file or a device as a disk.  The sector size is a power of two from 512 to
 * 64k.  Returns 0 or a positive errno.  At the time of the close nothing may
 * be under way.
 */
int	 os_user_bdev_open(const char *path, bool readonly,
	    unsigned int sector_size, struct os_bdev **);
void	 os_user_bdev_close(struct os_bdev *);

/* Ask everybody registered to give back about that many objects each. */
unsigned long os_user_reclaim(unsigned long want);

/* Let the next n calls of os_alloc fail. */
void	 os_user_fail_allocs(unsigned int n);

/* How much memory os_alloc has given and not had back. */
size_t	 os_user_allocated(void);

/* For os/user itself. */
void	 os_user_set_completion(bool);
void	 os_user_may_sleep(const char *);

#endif /* _OS_USER_OS_USER_H_ */
