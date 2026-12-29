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
 * What a program wants to have read or written: its memory, and how far one
 * has got with it.  Also the system's; port/ only hands it on.
 */
struct os_uio;

/*
 * Cached data.  Threads only.  Ranges are in bytes, the end is exclusive, and
 * an end of OS_VN_EOF means everything from the start on.
 *
 * Locks, from the outside in:
 *
 *	i_rwsem			reading takes it shared, all else exclusive
 *	invalidate_lock		keeps space from being taken from under cached
 *				data; faults on mapped pages take it shared
 *	the system's own	for its pages, and pages that are busy
 *	transactions, ILOCK	in xport_read_map and xport_writeback
 *
 * No function here is called with a transaction or ILOCK held, but for
 * os_vn_dirty.  So all of them may read, write back and wait for pages.  A
 * program's memory may be a mapping of this very file.  Its page fault must
 * not take i_rwsem.  It takes invalidate_lock, for reading by way of
 * xport_read_fault_enter if the page is not in the cache, and for writing by
 * way of xport_write_fault.
 *
 *			i_rwsem		invalidate_lock
 *	os_vn_read	shared		-
 *	os_vn_write	exclusive	-
 *	os_vn_zero	exclusive	exclusive
 *	os_vn_redirty	exclusive	exclusive
 *	os_vn_discard	exclusive	exclusive, unless nobody has the file
 *	os_vn_invalidate	exclusive	exclusive
 *	os_vn_setsize	exclusive	exclusive
 *	os_vn_sync	any		any
 *	os_vn_flush	any		any
 *	os_vn_next_dirty	any	any
 *	os_vn_dirty	any		any
 *
 * os_vn_sync writes back the dirty data in the range, waits for it and
 * returns 0 or a positive errno, including one left by an earlier write back
 * nobody has heard of yet.
 *
 * os_vn_discard throws cached data away, written back or not, also where it
 * is mapped by a process, and first waits for writing in progress: the blocks
 * will be given to others after it.  A page that is only partly in the range
 * stays, with that part of it cleared, and dirty if it was.
 *
 * os_vn_invalidate throws clean data away.  It returns EBUSY if some of the
 * range was dirty or could not be let go.
 *
 * os_vn_setsize tells the system the new size of the file, before any data
 * past a new, smaller end is discarded.
 *
 * os_vn_read copies data to the program, len bytes from pos on, which are all
 * before the end of the file.  Pages not in the cache are filled as
 * xport_read_map says, and cleared past the end of the file.
 *
 * os_vn_write copies from the program into the cache.  The space for the range
 * has been reserved.  Of a page that is not in the cache the part outside of
 * the range has to be read first, unless it is past the end of the file, where
 * it is cleared.  Changed data is dirty and counts as such in the calls
 * below before the page is let go; if it goes past the end of the file,
 * xport_size_raise() comes before that too.
 *
 * Both set *done to the bytes copied, also when they fail, and return EFAULT
 * if the program's memory is not there.
 *
 * os_vn_zero clears a range, os_vn_redirty leaves it as it is.  Either way it
 * is read if need be and is dirty afterwards, as with os_vn_write.  When a
 * write fault fails half way, os_vn_redirty is also called with the locks of
 * xport_write_fault only.
 *
 * os_vn_next_dirty finds the first data at or after *start and before *end
 * that is dirty or being written, and sets *start and *end to it, or to more
 * of the pages around it.  It returns false if there is none.  Space is given
 * back where it finds nothing, so it must not miss any.
 *
 * os_vn_flush starts to write back what is dirty and does not wait.  It is a
 * hint.
 *
 * os_vn_dirty says whether any of the data is dirty or being written.  It is
 * a hint, may be called with any lock held and must not sleep.
 */
#define OS_VN_EOF	INT64_MAX

int	 os_vn_sync(struct os_vnode *vn, int64_t start, int64_t end);
void	 os_vn_discard(struct os_vnode *vn, int64_t start, int64_t end);
int	 os_vn_invalidate(struct os_vnode *vn, int64_t start, int64_t end);
void	 os_vn_setsize(struct os_vnode *vn, int64_t size);
int	 os_vn_read(struct os_vnode *vn, struct os_uio *uio, int64_t pos,
	    size_t len, size_t *done);
int	 os_vn_write(struct os_vnode *vn, struct os_uio *uio, int64_t pos,
	    size_t len, size_t *done);
int	 os_vn_zero(struct os_vnode *vn, int64_t start, int64_t end);
int	 os_vn_redirty(struct os_vnode *vn, int64_t start, int64_t end);
bool	 os_vn_next_dirty(struct os_vnode *vn, int64_t *start, int64_t *end);
void	 os_vn_flush(struct os_vnode *vn);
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
