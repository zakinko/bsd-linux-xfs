/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Files, their cached data and the caller's identity, as XFS needs them.
 * See os.h for the words used here.
 *
 * Who owns what.  XFS has its own cache of inodes.  A struct inode, declared
 * in linux/fs.h, is a part of each of them and carries a reference count that
 * port/ keeps.  The system has an object of its own for a file that is in
 * use, a vnode for instance; here it is called struct os_vnode and nothing is
 * known about it.  At most one of them belongs to an inode at a time:
 *
 *	xport_inode_attach()	the system has made its object; it now holds
 *				one reference to the inode
 *	xport_inode_detach()	the system is about to destroy its object; it
 *				must already have written back and thrown away
 *				the cached data, and drops its reference with
 *				iput() after this returns
 *
 * So the cache of the system is the only one that keeps an unused file
 * around, and XFS follows: when the last reference goes, the inode is handed
 * to XFS to be inactivated and reclaimed.  An inode without an object has no
 * cached data, and XFS uses many of them that way (while it recovers the log,
 * walks unlinked files, ...).
 *
 * The functions of the first group below get the object as attach was given
 * it.  It stays attached until they return, because detach waits for them.
 * They must therefore not wait for anything that may itself wait for detach
 * of this object to finish.
 */

#ifndef _PORT_OS_VFS_H_
#define _PORT_OS_VFS_H_

#include "os_block.h"

struct os_vnode;		/* belongs to os/<name> */

/*
 * Cached data.  Threads only.  Ranges are in bytes, the end is exclusive, and
 * an end of OS_VN_EOF means everything from the start on.  The caller holds
 * the lock of the inode that keeps new I/O out (i_rwsem) unless noted, and no
 * other lock of XFS that write back would need.
 *
 * os_vn_sync writes back the dirty data in the range, waits for it and
 * returns 0 or a positive errno, including one left by an earlier write back
 * nobody has heard of yet.
 *
 * os_vn_discard throws cached data away, written back or not, also where it
 * is mapped by a process.  A page that is only partly in the range stays,
 * with that part of it cleared.
 *
 * os_vn_invalidate throws clean data away.  It returns EBUSY if some of the
 * range was dirty or could not be let go.
 *
 * os_vn_setsize tells the system the new size of the file, before any data
 * past a new, smaller end is discarded.
 *
 * os_vn_dirty says whether any of the data is dirty or being written.  It is
 * a hint, may be called with any lock held and must not sleep.
 */
#define OS_VN_EOF	INT64_MAX

int	 os_vn_sync(struct os_vnode *vn, int64_t start, int64_t end);
void	 os_vn_discard(struct os_vnode *vn, int64_t start, int64_t end);
int	 os_vn_invalidate(struct os_vnode *vn, int64_t start, int64_t end);
void	 os_vn_setsize(struct os_vnode *vn, int64_t size);
bool	 os_vn_dirty(struct os_vnode *vn);

/*
 * The mount.  os_mount is what the system passed to xport_mount().
 *
 * os_mount_sync_data writes back the cached data of every file of the mount
 * and waits for it.  Threads only; no lock of XFS is held.
 */
struct os_mount;		/* belongs to os/<name> */

int	 os_mount_sync_data(struct os_mount *m);

/*
 * An external log or realtime device named in the mount options.  Returns 0
 * or a positive errno.
 */
int	 os_bdev_open(const char *path, bool readonly, struct os_bdev **bp);
void	 os_bdev_close(struct os_bdev *b);

/*
 * The calling thread's identity.  Whether it may do what it asks for has been
 * decided by the system before it calls XFS; these are for what is left: the
 * owner of a new file, and the rules about reserved space and the set group
 * id bit.
 */
enum os_priv {
	OS_PRIV_ADMIN,		/* manage file systems */
	OS_PRIV_OWNER,		/* act as the owner of any file */
	OS_PRIV_SETID,		/* keep set id bits of groups it is not in */
	OS_PRIV_RESOURCE	/* use reserved space, exceed limits */
};

uint32_t os_cred_uid(void);
uint32_t os_cred_gid(void);
bool	 os_cred_in_group(uint32_t gid);
bool	 os_cred_has(enum os_priv p);

#endif /* _PORT_OS_VFS_H_ */
