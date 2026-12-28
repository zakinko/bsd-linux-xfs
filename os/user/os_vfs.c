/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Who the caller is, and devices by name.  vnode.c and cache.c have the files.
 */

#include <unistd.h>

#include "os_vfs.h"
#include "os_user.h"

int
os_bdev_open(const char *path, bool readonly, struct os_bdev **bp)
{
	return os_user_bdev_open(path, readonly, 512, bp);
}

void
os_bdev_close(struct os_bdev *b)
{
	os_user_bdev_close(b);
}

uint32_t
os_cred_uid(void)
{
	return geteuid();
}

uint32_t
os_cred_gid(void)
{
	return getegid();
}

bool
os_cred_in_group(uint32_t gid)
{
	return gid == getegid();
}

/* The program is the only user of the file system. */
bool
os_cred_has(enum os_priv p)
{
	return true;
}
