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
#include <linux/statfs.h>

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
	bool		 noatime;	/* reading does not change the file */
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

int	 xport_statfs(struct super_block *, struct kstatfs *);

/*
 * Are "a" and "A" one name?  Then a cache of names that tells them apart must
 * not keep that a name is not there.
 */
bool	 xport_nocase(struct super_block *);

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

/*
 * An open file has been closed for the last time by whoever had opened it.
 * XFS may give back space it has reserved past the end.
 */
void	 xport_release(struct inode *, bool written);

/*
 * An operation of the system on the object, as port/ itself does them: enter
 * returns the object, or NULL if it is gone, and keeps detach waiting until
 * the exit.
 */
struct os_vnode *xport_inode_enter(struct inode *);
void	 xport_inode_exit(struct inode *);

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
 * flags is 0, XATTR_CREATE or XATTR_REPLACE.  Without a value the attribute is
 * removed.  Only regular files and directories have attributes that begin with
 * "user."; EPERM otherwise.
 */
int	 xport_setxattr(struct inode *, const char *name, const void *value,
	    size_t size, int flags);

/*
 * Changing names.  The system has checked permissions, and the names, which
 * are neither "." nor "..".  All that follow from the state of the files is
 * checked here, with the locks held, as other threads may be at work on the
 * same directories: that a name is free or not, that a directory is empty,
 * is still there, or is not moved below itself, and the immutable and
 * append only flags.  The caller holds no lock of ours.
 *
 * mode has the type of the file.  *ipp gets a reference to the new file.
 *
 * remove and rename look the names up themselves and take no notice of what
 * the system has found before.  dir says that the name must be that of a
 * directory, as for rmdir(2), or must not.  flags are RENAME_* in linux/fs.h.
 */
int	 xport_create(struct inode *dir, const char *name, size_t len,
	    umode_t mode, dev_t rdev, struct inode **ipp);
int	 xport_symlink(struct inode *dir, const char *name, size_t len,
	    const char *target, struct inode **ipp);
int	 xport_link(struct inode *dir, const char *name, size_t len,
	    struct inode *);
int	 xport_remove(struct inode *dir, const char *name, size_t len,
	    bool isdir);
int	 xport_rename(struct inode *sdir, const char *sname, size_t slen,
	    struct inode *tdir, const char *tname, size_t tlen,
	    unsigned int flags);

/*
 * Changing attributes, ATTR_* in linux/fs.h.  ATTR_ATIME and ATTR_MTIME
 * without the _SET that goes with it mean now.  Set id bits go when the size
 * changes, as with a write; on a change of owner the system asks for what it
 * wants with ATTR_MODE.
 */
int	 xport_setattr(struct inode *, struct iattr *);

/*
 * Set and clear flags of a file, of FS_XFLAG_IMMUTABLE, FS_XFLAG_APPEND and
 * FS_XFLAG_NODUMP; EINVAL for any other.  xport_getattr() tells of them.  What
 * is changed through names, attributes and data heeds the first two from then
 * on, but whoever has the file mapped or dirty data in the cache may finish.
 */
int	 xport_setflags(struct inode *, u32 set, u32 clear);

/*
 * Where the data of a file is, for reading.  Gives the map that holds pos,
 * which is before the end of len bytes to look at; see linux/iomap.h.  A
 * type of IOMAP_MAPPED means that byte p of the file is byte
 * map->addr + (p - map->offset) of the device map->bdev->bd_os, and all others
 * read as zeroes.  Space reserved for data that is not there yet is among
 * them.
 *
 * Nothing keeps the map true after the return but the caller's holding
 * i_rwsem, being between xport_read_fault_enter and exit, or having the range
 * busy in its cache since before the call, which os_vn_discard waits for.  Takes ILOCK, may read from the disk and allocate memory, and starts no
 * transaction.
 */
int	 xport_read_map(struct inode *, loff_t pos, u64 len, struct iomap *);

/*
 * Data of files.
 *
 * XFS decides on the space, the system's cache has the data:
 *
 *	xport_write		takes i_rwsem, reserves space for a piece of
 *				the range, has os_vn_write() copy into the
 *				cache, and gives back what was not used
 *	xport_write_fault	the same for a page that is mapped
 *	xport_writeback		turns reservations into blocks and starts to
 *				write; when the data is on the disk, does what
 *				is to be done to the map of the file and then
 *				calls back
 *
 * So everything dirty has space, and a full disk is found by the program that
 * writes, not later.
 *
 * Read and write go through XFS and come back through os_vn_read and
 * os_vn_write.  *done is set in any case.  The offset is at *pos and moves on.
 */
#define XPORT_IO_APPEND	0x1	/* at the end, wherever that is; sets *pos */
#define XPORT_IO_DSYNC	0x2	/* on stable storage afterwards */
#define XPORT_IO_SYNC	0x4	/* with all metadata */

int	 xport_read(struct inode *, struct os_uio *, loff_t *pos, size_t len,
	    size_t *done);
int	 xport_write(struct inode *, struct os_uio *, loff_t *pos, size_t len,
	    int flags, size_t *done);

/*
 * Only for os_vn_write.  size is that of the file as far as anybody can see;
 * the one on the disk follows when the data has been written.  Any context.
 */
void	 xport_size_raise(struct inode *, int64_t size);

/*
 * A process wants to write to a page that is mapped, len bytes at pos, whole
 * pages.  Once there is space, ready is called, and must make the page dirty
 * and may allow writing to it; it may return a positive errno.  It holds
 * invalidate_lock, so nobody can take the space away before it returns.  The
 * page is not busy when this is called: others wait for busy pages with that
 * lock held.
 *
 * Every page has to come here again after it has been written back.  Its
 * blocks may be shared with other files by then.
 *
 * Returns EAGAIN if it has to be tried again, and EFAULT if the page is past
 * the end.  May start transactions, and wait for data to be written back if
 * space is short.
 */
int	 xport_write_fault(struct inode *, loff_t pos, size_t len,
	    int (*ready)(void *arg), void *arg);

/*
 * A process wants to read a page that is mapped and not in the cache.  From
 * xport_read_map until the page is busy and its data has been asked for, its
 * blocks must not be given to others.  Reading through xport_read needs none
 * of this, as that holds i_rwsem.  The thread that enters must also exit, and
 * must have no page busy when it enters.
 */
void	 xport_read_fault_enter(struct inode *);
void	 xport_read_fault_exit(struct inode *);

/*
 * A piece of dirty data for xport_writeback.  The system fills in the first
 * part, and marks the data as being written before the call; it leaves the
 * struct and the data alone until done has been called.  pos and len are
 * multiples of the size of a block.  If blocks are larger than pages, all
 * pages of a block have to go together, also if some are clean.  The memory
 * is mapped, and what is past the end of the file will be cleared.
 *
 * done gets 0 or a positive errno.  After an error its space may be gone, and
 * all that is left to do is to remember the error for the next os_vn_sync(),
 * and to treat the data as clean or drop it.
 *
 * Data past the end of the file is not written, and is as good as clean: it is
 * of a file somebody is making shorter, or zeroes for one that is getting
 * longer.  That is why xport_size_raise() has to be called while nobody can
 * write the new data back yet.
 */
struct xport_wb {
	loff_t	 pos;
	size_t	 len;
	void	*data;
	void	(*done)(struct xport_wb *, int error);
	void	*arg;

	/* for port/ only */
	atomic_t wb_left;
	int	 wb_error;
};

/*
 * Write n pieces of one file, best in the order of their offsets.  done is
 * called exactly once for each, whatever happens, perhaps before this returns
 * and perhaps in completion context.  Unless data only goes over other
 * data, it is called by a thread of XFS's after a transaction.
 *
 * Returns the first error of those that were found at once; done has been
 * told as well.
 *
 * Sleeps: takes ILOCK, starts transactions, waits for space in the log and
 * for buffers, and allocates memory without waiting for file systems.  The
 * thread that frees memory for all others must not call this, nor wait for one
 * who does.
 */
int	 xport_writeback(struct inode *, struct xport_wb **, unsigned int n);

/*
 * The same for one piece, from the thread that frees memory: never sleeps for
 * a lock, a transaction or memory, only for as long as os_bdev_submit does.
 * Works if the data goes over blocks of the file that are in one piece, have
 * been written before and are not shared.  Otherwise returns EAGAIN, and done
 * will not be called; then wake a thread that uses xport_writeback.
 */
int	 xport_writeback_nowait(struct inode *, struct xport_wb *);

/* For xport_writeback_nowait itself. */
bool	 xport_wb_valid(const struct inode *, const struct xport_wb *);
int	 xport_wb_overwrite(struct inode *, struct xport_wb *,
	    const struct iomap *, loff_t end);

/*
 * Have data and metadata of a file on stable storage, data from start on up to
 * end, which may be OS_VN_EOF.  With dataonly, metadata only as far as it is
 * needed to read the data again.
 */
int	 xport_fsync(struct inode *, loff_t start, loff_t end, bool dataonly);

/*
 * The space of a file; mode is one of FALLOC_FL_* in linux/falloc.h, and
 * perhaps FALLOC_FL_KEEP_SIZE.
 */
int	 xport_fallocate(struct inode *, int mode, loff_t pos, loff_t len);

/*
 * Have two ranges share their blocks, like FICLONERANGE of Linux.  len may be
 * 0, for all of the file from pos on.
 */
int	 xport_clone(struct inode *from, loff_t from_pos, struct inode *to,
	    loff_t to_pos, loff_t len);

/* Move *pos to the next data or the next hole.  ENXIO if there is none. */
int	 xport_seek(struct inode *, loff_t *pos, bool data);

/* The file was read in a way that does not come through here. */
void	 xport_accessed(struct inode *);

#endif /* _PORT_XPORT_H_ */
