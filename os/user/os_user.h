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

/*
 * For a disk whose power will fail: remember every write until the next flush.
 * To be called before the disk is opened.
 *
 * os_user_crash takes back all writes since the last flush of each disk, does
 * a random part of them again, in their order, and ends the process with
 * status 0.  os_user_crash_after has it happen by itself after that many
 * writes.
 */
void	 os_user_bdev_remember(void);
void	 os_user_crash(unsigned int seed) __attribute__((__noreturn__));
void	 os_user_crash_after(unsigned long writes, unsigned int seed);

/*
 * The calling thread is the one that frees memory, until told otherwise.  To
 * sleep is a panic then, but it may do I/O.
 */
void	 os_user_set_reclaim(bool);

/* For os/user itself. */
void	 os_user_set_completion(bool);
void	 os_user_may_sleep(const char *);
void	 os_user_may_submit(const char *);

#endif /* _OS_USER_OS_USER_H_ */
