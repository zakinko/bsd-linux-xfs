/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * A system without a page cache.  Programs read files straight from the disk,
 * so there is never any cached data to write back or throw away.
 */

#include <unistd.h>

#include "os_vfs.h"
#include "os_user.h"

int
os_vn_sync(struct os_vnode *vn, int64_t start, int64_t end)
{
	return 0;
}

void
os_vn_discard(struct os_vnode *vn, int64_t start, int64_t end)
{
}

int
os_vn_invalidate(struct os_vnode *vn, int64_t start, int64_t end)
{
	return 0;
}

void
os_vn_setsize(struct os_vnode *vn, int64_t size)
{
}

bool
os_vn_dirty(struct os_vnode *vn)
{
	return false;
}

int
os_mount_sync_data(struct os_mount *m)
{
	return 0;
}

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
