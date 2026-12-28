/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What the glue in os/<name> calls.  Everything here is for threads only
 * unless it says otherwise, and returns 0 or a positive errno the system
 * knows.
 *
 * A file is a struct inode.  Its operations are in ip->i_op, those of the
 * mount in sb->s_op, and both return negative errnos, some of them only known
 * to XFS: they are xfs/ itself, and xport_errno_out() has to translate.
 * linux/fs.h has the declarations and linux/dcache.h explains the arguments
 * that name files.
 */

#ifndef _PORT_XPORT_H_
#define _PORT_XPORT_H_

#include <linux/fs.h>
#include <linux/iomap.h>

/*
 * Start and stop XFS.  Once each, with no mount before or after.
 */
int	 xport_init(void);
void	 xport_fini(void);

/*
 * Mount.  The device is open, exclusively, and stays so until xport_unmount
 * returns.  options is a list like "logbufs=8,nouuid" or NULL.  dev only
 * serves to tell mounts apart.
 *
 * The root directory is d_inode(sb->s_root); it stays referenced.
 */
struct xport_mount_args {
	struct os_bdev	*bdev;
	struct os_mount	*mnt;
	const char	*options;
	dev_t		 dev;
	bool		 readonly;
	bool		 quiet;		/* no complaint if it is not XFS */
};

int	 xport_mount(const struct xport_mount_args *, struct super_block **);
int	 xport_remount(struct super_block *, const char *options,
	    bool readonly);

/*
 * The system has detached all its objects and dropped every reference to an
 * inode before this.  It cannot fail.
 */
void	 xport_unmount(struct super_block *);

/* Write everything to stable storage. */
int	 xport_sync(struct super_block *);

/*
 * See os_vfs.h.  attach fails with EBUSY if the inode has an object already,
 * in which case the reference stays with the caller.
 */
int	 xport_inode_attach(struct inode *, struct os_vnode *);
void	 xport_inode_detach(struct inode *);

/*
 * The object that belongs to the inode, or NULL.  It may be on its way out
 * unless the caller has a way to know better.  Any context.
 */
struct os_vnode *xport_inode_vnode(struct inode *);

/*
 * The file is open for writing.  XFS then leaves the space it has reserved
 * past the end alone.
 */
void	 xport_inode_open_write(struct inode *);
void	 xport_inode_close_write(struct inode *);

/* The system should let go of its object as soon as it is not in use. */
bool	 xport_inode_dontcache(const struct inode *);

/*
 * Look up one name, but not ".", and get a reference to the file.
 */
int	 xport_lookup(struct inode *dir, const char *name, size_t len,
	    struct inode **);

/*
 * Get a reference to a file by its number.  The number may come from anywhere,
 * a file server's client for one; the answer is ESTALE if no file has it, or
 * one that XFS keeps to itself.  The caller compares i_generation if it knows
 * what that should be.
 */
int	 xport_iget(struct super_block *, u64 ino, struct inode **);

/*
 * Read names from ctx->pos on, which is 0 at first.  See struct dir_context
 * in linux/fs.h.  "." and ".." are among them.  The caller holds no lock.
 */
int	 xport_readdir(struct inode *dir, struct dir_context *);

/*
 * The attributes of a file, and the target of a symbolic link, which is
 * terminated and must be given to kfree() after use.
 */
int	 xport_getattr(struct inode *, struct kstat *);
int	 xport_readlink(struct inode *, char **);

/*
 * Extended attributes, by their full name ("user.x").  size is the space on
 * entry and the length on return.  With no space at all only the length is
 * returned; otherwise ERANGE if it does not fit.  The list is a sequence of
 * terminated names.
 */
int	 xport_getxattr(struct inode *, const char *name, void *buf,
	    size_t *size);
int	 xport_listxattr(struct inode *, char *buf, size_t *size);

/*
 * Where the data of a file is, for reading.  Gives the map that holds pos,
 * which is before the end of len bytes to look at; see linux/iomap.h.  A
 * type of IOMAP_MAPPED means that byte p of the file is byte
 * map->addr + (p - map->offset) of the device map->bdev->bd_os, and all others
 * read as zeroes.  A delayed allocation cannot be found in the cache's
 * absence.
 *
 * Nothing keeps the map true after the return but the caller's holding
 * i_rwsem, or having the range locked in its cache.
 */
int	 xport_read_map(struct inode *, loff_t pos, u64 len, struct iomap *);

#endif /* _PORT_XPORT_H_ */
