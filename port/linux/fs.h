/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FS_H_
#define _PORT_LINUX_FS_H_

/*
 * The part of Linux's VFS that XFS is written against, cut down to what xfs/
 * uses.  The functions are in port/vfs.c and port/super.c; the system reaches
 * them through port/xport.h.  os_vfs.h explains how an inode here and the
 * object of the system's belong together.
 */

#include <linux/atomic.h>
#include <linux/bitops.h>
#include <linux/bug.h>
#include <linux/compiler.h>
#include <linux/completion.h>
#include <linux/dcache.h>
#include <linux/err.h>
#include <linux/kdev_t.h>
#include <linux/list.h>
#include <linux/llist.h>
#include <linux/mnt_idmapping.h>
#include <linux/overflow.h>
#include <linux/percpu_counter.h>
#include <linux/radix-tree.h>
#include <linux/rbtree.h>
#include <linux/rcupdate.h>
#include <linux/refcount.h>
#include <linux/rwsem.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/stat.h>
#include <linux/string.h>
#include <linux/time64.h>
#include <linux/uidgid.h>
#include <linux/uio.h>
#include <linux/uuid.h>
#include <linux/wait.h>
#include <linux/xarray.h>
#include <linux/xattr.h>
#include <asm/page.h>
#include "os_vfs.h"

struct backing_dev_info;
struct block_device;
struct export_operations;
struct fiemap_extent_info;
struct file;
struct file_kattr;
struct fs_context;
struct fs_parameter_spec;
struct fserror_event;
struct inode;
struct iomap;
struct iov_iter;
struct kiocb;
struct kstatfs;
struct module;
struct posix_acl;
struct qc_dqblk;
struct seq_file;
struct shrink_control;
struct super_block;

/*
 * Cached data; see linux/pagemap.h.
 */
struct address_space;
struct folio;
struct readahead_control;
struct swap_info_struct;
struct writeback_control;

struct address_space_operations {
	int	(*read_folio)(struct file *, struct folio *);
	void	(*readahead)(struct readahead_control *);
	int	(*writepages)(struct address_space *,
		    struct writeback_control *);
	void	*dirty_folio;
	void	*release_folio;
	void	*invalidate_folio;
	sector_t (*bmap)(struct address_space *, sector_t);
	void	*migrate_folio;
	void	*is_partially_uptodate;
	void	*error_remove_folio;
	int	(*swap_activate)(struct swap_info_struct *, struct file *,
		    sector_t *);
};

struct address_space {
	struct inode			*host;
	const struct address_space_operations *a_ops;
	struct rw_semaphore		 invalidate_lock;
	gfp_t				 gfp_mask;
	unsigned int			 min_order;
	bool				 stable_writes;

	/*
	 * Always 0.  XFS only looks after it has had the data thrown away, or
	 * when the file is empty.
	 */
	unsigned long			 nrpages;
};

/*
 * i_flags
 */
#define S_SYNC		0x0001
#define S_NOATIME	0x0002
#define S_APPEND	0x0004
#define S_IMMUTABLE	0x0008
#define S_NOCMTIME	0x0080
#define S_SWAPFILE	0x0100
#define S_PRIVATE	0x0200
#define S_DAX		0

#define IS_SYNC(ip)							\
	(((ip)->i_sb->s_flags & SB_SYNCHRONOUS) || ((ip)->i_flags & S_SYNC))
#define IS_APPEND(ip)		(((ip)->i_flags & S_APPEND) != 0)
#define IS_IMMUTABLE(ip)	(((ip)->i_flags & S_IMMUTABLE) != 0)
#define IS_NOCMTIME(ip)		(((ip)->i_flags & S_NOCMTIME) != 0)
#define IS_SWAPFILE(ip)		(((ip)->i_flags & S_SWAPFILE) != 0)
#define IS_PRIVATE(ip)		(((ip)->i_flags & S_PRIVATE) != 0)
#define IS_I_VERSION(ip)	(((ip)->i_sb->s_flags & SB_I_VERSION) != 0)
#define IS_DAX(ip)		((void)(ip), false)

/*
 * Flags of a file as programs get and set them.  XFS never stores these; the
 * numbers are the ones of Linux's FS_IOC_FSGETXATTR, for a system that passes
 * them on.
 */
#define FS_XFLAG_REALTIME	0x00000001
#define FS_XFLAG_PREALLOC	0x00000002
#define FS_XFLAG_IMMUTABLE	0x00000008
#define FS_XFLAG_APPEND		0x00000010
#define FS_XFLAG_SYNC		0x00000020
#define FS_XFLAG_NOATIME	0x00000040
#define FS_XFLAG_NODUMP		0x00000080
#define FS_XFLAG_RTINHERIT	0x00000100
#define FS_XFLAG_PROJINHERIT	0x00000200
#define FS_XFLAG_NOSYMLINKS	0x00000400
#define FS_XFLAG_EXTSIZE	0x00000800
#define FS_XFLAG_EXTSZINHERIT	0x00001000
#define FS_XFLAG_NODEFRAG	0x00002000
#define FS_XFLAG_FILESTREAM	0x00004000
#define FS_XFLAG_DAX		0x00008000
#define FS_XFLAG_COWEXTSIZE	0x00010000
#define FS_XFLAG_CASEFOLD	0x00040000
#define FS_XFLAG_HASATTR	0x80000000

/* A range to discard, in bytes. */
struct fstrim_range {
	u64	 start;
	u64	 len;
	u64	 minlen;
};

/*
 * i_state.  I_DIRTY_* are never set: the system knows what it has cached, and
 * XFS logs a change of a time stamp at once.
 */
#define I_NEW		0x01
#define I_FREEING	0x02
#define I_LINKABLE	0x04
#define I_DONTCACHE	0x08
#define I_DIRTY_TIME	0x10
#define I_DIRTY_PAGES	0x20

#define IOP_XATTR	0x01

/*
 * Locks, in the order they are listed: s_rename, i_rwsem of directories and
 * then of files, i_data.invalidate_lock, i_lock, s_inode_list_lock.
 *
 * i_lock	i_state, i_os, i_os_busy, and i_count going to or from 0
 */
struct inode {
	umode_t			 i_mode;
	unsigned short		 i_opflags;
	kuid_t			 i_uid;
	kgid_t			 i_gid;
	unsigned int		 i_flags;
	unsigned int		 i_nlink;
	const struct inode_operations *i_op;
	const struct file_operations *i_fop;
	struct super_block	*i_sb;
	struct address_space	*i_mapping;
	u64			 i_ino;
	dev_t			 i_rdev;
	loff_t			 i_size;
	struct timespec64	 i_atime;
	struct timespec64	 i_mtime;
	struct timespec64	 i_ctime;
	uint32_t		 i_generation;
	unsigned int		 i_state;
	spinlock_t		 i_lock;
	struct rw_semaphore	 i_rwsem;
	atomic64_t		 i_version;
	atomic_t		 i_count;
	atomic_t		 i_dio_count;
	atomic_t		 i_writecount;	/* see xport_inode_open_write */
	struct list_head	 i_sb_list;
	union {
		struct rcu_head	 i_rcu;
	};
	struct address_space	 i_data;
	void			*i_private;
	struct os_vnode		*i_os;
	unsigned int		 i_os_busy;
};

/*
 * i_op.  The arguments of the directory operations are described in
 * linux/dcache.h.
 */
enum fs_update_time {
	FS_UPD_ATIME,
	FS_UPD_CMTIME
};

struct delayed_call {
	void	(*fn)(void *);
	void	*arg;
};

static inline void
set_delayed_call(struct delayed_call *dc, void (*fn)(void *), void *arg)
{
	dc->fn = fn;
	dc->arg = arg;
}

static inline void
do_delayed_call(struct delayed_call *dc)
{
	if (dc->fn != NULL)
		dc->fn(dc->arg);
}

#define kfree_link	xport_kfree_link
void	 kfree_link(void *);

#define ATTR_MODE	0x0001
#define ATTR_UID	0x0002
#define ATTR_GID	0x0004
#define ATTR_SIZE	0x0008
#define ATTR_ATIME	0x0010
#define ATTR_MTIME	0x0020
#define ATTR_CTIME	0x0040
#define ATTR_ATIME_SET	0x0080
#define ATTR_MTIME_SET	0x0100
#define ATTR_TIMES_SET	0x0200

struct iattr {
	unsigned int		 ia_valid;
	umode_t			 ia_mode;
	vfsuid_t		 ia_vfsuid;
	vfsgid_t		 ia_vfsgid;
	loff_t			 ia_size;
	struct timespec64	 ia_atime;
	struct timespec64	 ia_mtime;
	struct timespec64	 ia_ctime;
};

#define RENAME_NOREPLACE	0x1
#define RENAME_EXCHANGE		0x2
#define RENAME_WHITEOUT		0x4

struct inode_operations {
	struct dentry *(*lookup)(struct inode *, struct dentry *,
	    unsigned int);
	const char *(*get_link)(struct dentry *, struct inode *,
	    struct delayed_call *);
	struct posix_acl *(*get_inode_acl)(struct inode *, int, bool);
	int	(*create)(const struct mnt_idmap *, struct inode *,
		    struct dentry *, umode_t);
	int	(*link)(struct dentry *, struct inode *, struct dentry *);
	int	(*unlink)(struct inode *, struct dentry *);
	int	(*symlink)(const struct mnt_idmap *, struct inode *,
		    struct dentry *, const char *);
	struct dentry *(*mkdir)(const struct mnt_idmap *, struct inode *,
	    struct dentry *, umode_t);
	int	(*rmdir)(struct inode *, struct dentry *);
	int	(*mknod)(const struct mnt_idmap *, struct inode *,
		    struct dentry *, umode_t, dev_t);
	int	(*rename)(const struct mnt_idmap *, struct inode *,
		    struct dentry *, struct inode *, struct dentry *,
		    unsigned int);
	int	(*setattr)(const struct mnt_idmap *, struct dentry *,
		    struct iattr *);
	int	(*getattr)(const struct mnt_idmap *, const struct path *,
		    struct kstat *, u32, unsigned int);
	ssize_t	(*listxattr)(struct dentry *, char *, size_t);
	int	(*fiemap)(struct inode *, struct fiemap_extent_info *, u64,
		    u64);
	int	(*update_time)(struct inode *, enum fs_update_time,
		    unsigned int);
	void	(*sync_lazytime)(struct inode *);
	int	(*tmpfile)(const struct mnt_idmap *, struct inode *,
		    struct file *, umode_t);
	int	(*set_acl)(const struct mnt_idmap *, struct dentry *,
		    struct posix_acl *, int);
	int	(*fileattr_get)(struct dentry *, struct file_kattr *);
	int	(*fileattr_set)(const struct mnt_idmap *, struct dentry *,
		    struct file_kattr *);
};

/*
 * Reading a directory.  The actor is given one name at a time, not
 * terminated, with the position the entry has; it returns false when it can
 * take no more, and is then given the same name next time.
 */
struct dir_context;

typedef bool (*filldir_t)(struct dir_context *, const char *name, int len,
    loff_t pos, u64 ino, unsigned int type);

struct dir_context {
	filldir_t	 actor;
	loff_t		 pos;
};

#define DT_UNKNOWN	0
#define DT_FIFO		1
#define DT_CHR		2
#define DT_DIR		4
#define DT_BLK		6
#define DT_REG		8
#define DT_LNK		10
#define DT_SOCK		12
#define DT_WHT		14

static inline bool
dir_emit(struct dir_context *ctx, const char *name, int len, u64 ino,
    unsigned int type)
{
	return ctx->actor(ctx, name, len, ctx->pos, ino, type);
}

/*
 * An open file.  The system keeps those; port/ makes one up for each call.
 */
struct page;
struct pipe_inode_info;
struct vm_area_desc;
struct io_comp_batch;

struct file_operations {
	loff_t	(*llseek)(struct file *, loff_t, int);
	ssize_t	(*read)(struct file *, char *, size_t, loff_t *);
	ssize_t	(*read_iter)(struct kiocb *, struct iov_iter *);
	ssize_t	(*write_iter)(struct kiocb *, struct iov_iter *);
	ssize_t	(*splice_read)(struct file *, loff_t *,
		    struct pipe_inode_info *, size_t, unsigned int);
	void	*splice_write;
	void	*iopoll;
	int	(*iterate_shared)(struct file *, struct dir_context *);
	long	(*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
	int	(*mmap_prepare)(struct vm_area_desc *);
	int	(*open)(struct inode *, struct file *);
	int	(*release)(struct inode *, struct file *);
	int	(*fsync)(struct file *, loff_t, loff_t, int);
	void	*get_unmapped_area;
	long	(*fallocate)(struct file *, int, loff_t, loff_t);
	int	(*fadvise)(struct file *, loff_t, loff_t, int);
	loff_t	(*remap_file_range)(struct file *, loff_t, struct file *,
		    loff_t, loff_t, unsigned int);
	unsigned int fop_flags;
	void	*setlease;
};

#define FOP_MMAP_SYNC		0
#define FOP_BUFFER_RASYNC	0
#define FOP_BUFFER_WASYNC	0
#define FOP_DIO_PARALLEL_WRITE	0
#define FOP_DONTCACHE		0

/* Ways to move data that no system can come in by. */
#define iter_file_splice_write	NULL
#define iocb_bio_iopoll		NULL
#define thp_get_unmapped_area	NULL
#define generic_setlease	NULL
#define generic_read_dir	NULL

#define filemap_splice_read(in, ppos, pipe, len, flags)			\
	((void)(in), (ssize_t)-EOPNOTSUPP)
#define generic_fadvise(f, start, end, advice)	((void)(f), 0)

#define FMODE_READ	0x1
#define FMODE_WRITE	0x2
#define FMODE_NOCMTIME	0x4
#define FMODE_NOWAIT		0
#define FMODE_CAN_ODIRECT	0
#define FMODE_CAN_ATOMIC_WRITE	0

/* f_flags; the numbers are our own. */
#undef O_SYNC
#undef O_APPEND
#undef O_EXCL
#undef O_DSYNC
#undef __O_SYNC
#define __O_SYNC	0x1		/* with O_DSYNC: metadata too */
#define O_APPEND	0x2
#define O_EXCL		0x4
#define O_DSYNC		0x8
#define O_SYNC		(__O_SYNC | O_DSYNC)

struct file {
	unsigned int		 f_mode;
	unsigned int		 f_flags;
	struct path		 f_path;
	struct inode		*f_inode;
	struct address_space	*f_mapping;
	struct block_device	*f_bdev;	/* a device, not a file */
};

/* A read or write in progress. */
struct kiocb {
	struct file	*ki_filp;
	loff_t		 ki_pos;
	int		 ki_flags;
};

#define IOCB_NOWAIT	0x01
#define IOCB_APPEND	0x02
#define IOCB_DSYNC	0x04
#define IOCB_SYNC	0x08	/* with IOCB_DSYNC: metadata too */
#define IOCB_DIRECT	0x10	/* never set, so far */
#define IOCB_ATOMIC	0x20	/* never set */

#define file_mnt_idmap(f)	(&nop_mnt_idmap)
#define file_dentry(f)		((f)->f_path.dentry)

static inline struct inode *
file_inode(const struct file *f)
{
	return f->f_inode;
}

/* A new file without a name.  f_path.dentry is the caller's, as above. */
static inline void
d_tmpfile(struct file *f, struct inode *ip)
{
	ip->i_nlink--;
	d_instantiate(f->f_path.dentry, ip);
}

#define finish_open_simple(f, error)	((void)(f), (error))

/* How long data is expected to live.  Only zoned devices make use of it. */
enum rw_hint {
	WRITE_LIFE_NOT_SET,
	WRITE_LIFE_NONE,
	WRITE_LIFE_SHORT,
	WRITE_LIFE_MEDIUM,
	WRITE_LIFE_LONG,
	WRITE_LIFE_EXTREME
};

/*
 * Extended attributes
 */
struct xattr_handler {
	const char	*prefix;
	int		 flags;
	int		(*get)(const struct xattr_handler *, struct dentry *,
			    struct inode *, const char *, void *, size_t);
	int		(*set)(const struct xattr_handler *,
			    const struct mnt_idmap *, struct dentry *,
			    struct inode *, const char *, const void *,
			    size_t, int);
};

struct xattr {
	const char	*name;
	void		*value;
	size_t		 value_len;
};

#define inode_has_no_xattr(ip)	((void)(ip))

/*
 * The mount
 */
#define SB_RDONLY	0x0001
#define SB_SYNCHRONOUS	0x0010
#define SB_DIRSYNC	0x0080
#define SB_SILENT	0x8000
#define SB_POSIXACL	0x10000
#define SB_I_VERSION	0x800000
#define SB_LAZYTIME	0		/* not supported */
#define SB_NOATIME	0x0400
#define SB_ACTIVE	0x40000000

#define SB_I_CGROUPWB	0x1
#define SB_I_ALLOW_HSM	0x2

/*
 * A system that wants to freeze a mount for a snapshot keeps callers out
 * itself, and then uses s_op->sync_fs, freeze_fs and unfreeze_fs.
 */
enum {
	SB_UNFROZEN,
	SB_FREEZE_WRITE,
	SB_FREEZE_PAGEFAULT,
	SB_FREEZE_FS,
	SB_FREEZE_COMPLETE
};

struct sb_writers {
	int	 frozen;
};

struct lock_class_key;

struct file_system_type {
	const char			*name;
	int				 fs_flags;
	int				(*init_fs_context)(struct fs_context *);
	const struct fs_parameter_spec	*parameters;
	void				(*kill_sb)(struct super_block *);
	struct module			*owner;
	int				 i_mutex_dir_key;
};

#define FS_REQUIRES_DEV	0x01
#define FS_ALLOW_IDMAP	0x02
#define FS_MGTIME	0x04
#define FS_LBS		0x08

struct super_operations {
	struct inode *(*alloc_inode)(struct super_block *);
	void	(*destroy_inode)(struct inode *);
	int	(*drop_inode)(struct inode *);
	void	(*evict_inode)(struct inode *);
	void	(*put_super)(struct super_block *);
	int	(*sync_fs)(struct super_block *, int);
	int	(*freeze_fs)(struct super_block *);
	int	(*unfreeze_fs)(struct super_block *);
	int	(*statfs)(struct dentry *, struct kstatfs *);
	int	(*show_options)(struct seq_file *, struct dentry *);
	int	(*show_stats)(struct seq_file *, struct dentry *);
	long	(*nr_cached_objects)(struct super_block *,
		    struct shrink_control *);
	long	(*free_cached_objects)(struct super_block *,
		    struct shrink_control *);
	void	(*shutdown)(struct super_block *);
	void	(*report_error)(const struct fserror_event *);
};

struct super_block {
	dev_t				 s_dev;
	unsigned char			 s_blocksize_bits;
	unsigned long			 s_blocksize;
	loff_t				 s_maxbytes;
	struct file_system_type		*s_type;
	const struct super_operations	*s_op;
	const struct export_operations	*s_export_op;
	const struct xattr_handler * const *s_xattr;
	unsigned long			 s_flags;
	unsigned long			 s_iflags;
	unsigned long			 s_magic;
	struct dentry			*s_root;
	struct rw_semaphore		 s_umount;
	struct block_device		*s_bdev;
	struct file			*s_bdev_file;
	struct backing_dev_info		*s_bdi;
	struct sb_writers		 s_writers;
	void				*s_fs_info;
	u32				 s_time_gran;
	time64_t			 s_time_min;
	time64_t			 s_time_max;
	char				 s_id[32];
	uuid_t				 s_uuid;
	unsigned int			 s_max_links;
	struct user_namespace		*s_user_ns;
	spinlock_t			 s_inode_list_lock;
	struct list_head		 s_inodes;
	struct os_mount			*s_os;

	/*
	 * Who locks a directory and one below it holds this, and for writing
	 * if it is not simply its parent.
	 */
	struct rw_semaphore		 s_rename;
};

/*
 * Life of an inode
 */
#define inode_init_once			xport_inode_init_once
#define inode_init_always_gfp		xport_inode_init_always_gfp
#define __destroy_inode			xport_destroy_inode
#define inode_sb_list_add		xport_inode_sb_list_add
#define unlock_new_inode		xport_unlock_new_inode
#define igrab				xport_igrab
#define iput				xport_iput
#define evict_inodes			xport_evict_inodes

/* Once for each piece of memory; every use after that starts with _always. */
void	 inode_init_once(struct inode *);
int	 inode_init_always_gfp(struct super_block *, struct inode *, gfp_t);
void	 __destroy_inode(struct inode *);
void	 inode_sb_list_add(struct inode *);
void	 unlock_new_inode(struct inode *);
void	 evict_inodes(struct super_block *);

/*
 * igrab returns NULL if the inode is on its way out.  It may be called with a
 * spin lock held.  iput of the last reference may sleep and start a
 * transaction.
 */
struct inode *igrab(struct inode *);
void	 iput(struct inode *);

#define inode_init_always(sb, ip)	inode_init_always_gfp(sb, ip, GFP_NOFS)
#define alloc_inode_sb(sb, cache, gfp)	kmem_cache_alloc(cache, gfp)
#define ihold(ip)			((void)atomic_inc(&(ip)->i_count))
#define icount_read_once(ip)		atomic_read(&(ip)->i_count)

/* XFS finds inodes in its own cache. */
#define inode_fake_hash(ip)		((void)(ip))

/*
 * Answer of s_op->drop_inode: do not keep the inode once it is unused.  The
 * system's cache of files is the one that keeps it in use.
 */
#define inode_generic_drop(ip)		((void)(ip), 1)
#define clear_inode(ip)			((void)(ip))

#define init_special_inode(ip, mode, dev)				\
	((void)((ip)->i_rdev = (dev)))
#define special_file(m)							\
	(S_ISCHR(m) || S_ISBLK(m) || S_ISFIFO(m) || S_ISSOCK(m))
#define inode_wrong_type(ip, mode)					\
	((((ip)->i_mode ^ (mode)) & S_IFMT) != 0)
#define WHITEOUT_MODE	0
#define WHITEOUT_DEV	0

/*
 * i_state.  The callers of the raw ones are the only ones to know the inode,
 * or hold i_lock.
 */
#define inode_state_read_once(ip)	READ_ONCE((ip)->i_state)

static inline void
inode_state_assign_raw(struct inode *ip, unsigned int flags)
{
	WRITE_ONCE(ip->i_state, flags);
}

static inline void
inode_state_set_raw(struct inode *ip, unsigned int flags)
{
	inode_state_assign_raw(ip, ip->i_state | flags);
}

static inline void
inode_state_clear_raw(struct inode *ip, unsigned int flags)
{
	inode_state_assign_raw(ip, ip->i_state & ~flags);
}

static inline void
inode_state_set(struct inode *ip, unsigned int flags)
{
	lockdep_assert_held(&ip->i_lock);
	inode_state_set_raw(ip, flags);
}

static inline void
inode_state_clear(struct inode *ip, unsigned int flags)
{
	lockdep_assert_held(&ip->i_lock);
	inode_state_clear_raw(ip, flags);
}

#define d_mark_dontcache(ip)		xport_d_mark_dontcache(ip)
void	 xport_d_mark_dontcache(struct inode *);

/*
 * Links and sizes.  A 64 bit size cannot be read in one piece everywhere, so
 * i_size is written and read with atomic operations.
 */
static inline void
set_nlink(struct inode *ip, unsigned int n)
{
	ip->i_nlink = n;
}

static inline void
inc_nlink(struct inode *ip)
{
	ip->i_nlink++;
}

static inline void
drop_nlink(struct inode *ip)
{
	WARN_ON(ip->i_nlink == 0);
	ip->i_nlink--;
}

/*
 * XFS also reads i_size as the plain member it is, with the inode locked.
 * These are for when it is not, and must not see half of a change.
 */
static inline loff_t
i_size_read(const struct inode *ip)
{
	return atomic64_read((const atomic64_t *)&ip->i_size);
}

static inline void
i_size_write(struct inode *ip, loff_t size)
{
	atomic64_set((atomic64_t *)&ip->i_size, size);
}

static inline unsigned int
i_blocksize(const struct inode *ip)
{
	return ip->i_sb->s_blocksize;
}

/*
 * Checks for operations on two files.  remap_verify_area is about a range by
 * itself, generic_write_check_limits cuts it to what a file may hold, and
 * file_remove_privs takes away the set id bits, as a write does.
 */
#define remap_verify_area		xport_remap_verify_area
#define generic_write_check_limits	xport_generic_write_check_limits
#define file_remove_privs		xport_file_remove_privs
#define generic_remap_file_range_prep	xport_generic_remap_file_range_prep

int	 remap_verify_area(struct file *, loff_t pos, loff_t len, bool write);
int	 generic_write_check_limits(struct file *, loff_t pos, loff_t *len);
int	 file_remove_privs(struct file *);

/* Part of writing files, see linux/iomap.h. */
int	 generic_remap_file_range_prep(struct file *, loff_t, struct file *,
	    loff_t, loff_t *, unsigned int);

/*
 * What all kinds of files have in common when they are read and written.
 */
#define generic_write_checks	xport_generic_write_checks
#define generic_write_sync	xport_generic_write_sync
#define generic_file_read_iter	xport_generic_file_read_iter
#define file_modified		xport_file_modified
#define file_update_time	xport_file_update_time
#define file_accessed		xport_file_accessed
#define vfs_setpos		xport_vfs_setpos
#define generic_file_llseek	xport_generic_file_llseek

/* The bytes to write, cut to the limits, or a negative errno. */
ssize_t	 generic_write_checks(struct kiocb *, struct iov_iter *);
ssize_t	 generic_write_sync(struct kiocb *, ssize_t written);
ssize_t	 generic_file_read_iter(struct kiocb *, struct iov_iter *);

/* i_rwsem is held for writing. */
int	 file_modified(struct file *);
int	 file_update_time(struct file *);
void	 file_accessed(struct file *);
loff_t	 vfs_setpos(struct file *, loff_t, loff_t max);

/* The system keeps the position in the file. */
loff_t	 generic_file_llseek(struct file *, loff_t, int whence);

/* For llseek, which does nothing else. */
#undef SEEK_DATA
#undef SEEK_HOLE
#define SEEK_DATA	3
#define SEEK_HOLE	4

#define REMAP_FILE_DEDUP	0x1	/* only if the data is the same */
#define REMAP_FILE_CAN_SHORTEN	0x2
#define REMAP_FILE_ADVISORY	(REMAP_FILE_CAN_SHORTEN)

#define kiocb_modified(iocb)		file_modified((iocb)->ki_filp)
#define generic_file_open(ip, f)	((void)(ip), (void)(f), 0)
#define inode_newsize_ok(ip, size)					\
	((size) > (ip)->i_sb->s_maxbytes ? -EFBIG : 0)

/* Nothing remembers that a file has no set id bits to be cleared. */
#define IS_NOSEC(ip)		false

#define file_start_write(f)	((void)(f))	/* see SB_UNFROZEN */
#define file_end_write(f)	((void)(f))

#define MAX_LFS_FILESIZE	((loff_t)INT64_MAX)
#define MAX_RW_COUNT		(INT_MAX & ~(PAGE_SIZE - 1))

/*
 * Owners
 */
#define i_user_ns(ip)		((ip)->i_sb->s_user_ns)
#define i_uid_read(ip)		((ip)->i_uid.val)
#define i_gid_read(ip)		((ip)->i_gid.val)
#define i_uid_write(ip, u)	((void)((ip)->i_uid.val = (u)))
#define i_gid_write(ip, g)	((void)((ip)->i_gid.val = (g)))
#define mapped_fsuid(m, ns)	((void)(ns), KUIDT_INIT(os_cred_uid()))
#define mapped_fsgid(m, ns)	((void)(ns), KGIDT_INIT(os_cred_gid()))
#define inode_fsuid_set(ip, m)	((void)((ip)->i_uid = mapped_fsuid(m, NULL)))

static inline vfsuid_t
i_uid_into_vfsuid(const struct mnt_idmap *m, const struct inode *ip)
{
	return (vfsuid_t){ ip->i_uid.val };
}

static inline vfsgid_t
i_gid_into_vfsgid(const struct mnt_idmap *m, const struct inode *ip)
{
	return (vfsgid_t){ ip->i_gid.val };
}

static inline bool
i_uid_needs_update(const struct mnt_idmap *m, const struct iattr *a,
    const struct inode *ip)
{
	return (a->ia_valid & ATTR_UID) && a->ia_vfsuid.val != ip->i_uid.val;
}

static inline bool
i_gid_needs_update(const struct mnt_idmap *m, const struct iattr *a,
    const struct inode *ip)
{
	return (a->ia_valid & ATTR_GID) && a->ia_vfsgid.val != ip->i_gid.val;
}

#define inode_init_owner	xport_inode_init_owner
#define setattr_prepare		xport_setattr_prepare
#define setattr_copy		xport_setattr_copy

void	 inode_init_owner(const struct mnt_idmap *, struct inode *,
	    const struct inode *dir, umode_t);

/*
 * Whether the caller may make the change is for the system to have decided.
 * This checks that it can be made, and clears a set group id bit that must not
 * stay.
 */
int	 setattr_prepare(const struct mnt_idmap *, struct dentry *,
	    struct iattr *);
void	 setattr_copy(const struct mnt_idmap *, struct inode *,
	    const struct iattr *);

/*
 * Time stamps
 */
#define current_time		xport_current_time
#define inode_set_ctime_current	xport_inode_set_ctime_current
#define fill_mg_cmtime		xport_fill_mg_cmtime

struct timespec64 current_time(struct inode *);
struct timespec64 inode_set_ctime_current(struct inode *);
void	 fill_mg_cmtime(struct kstat *, u32 mask, struct inode *);

#define XPORT_INODE_TIME(x)						\
static inline struct timespec64						\
inode_get_##x(const struct inode *ip)					\
{									\
	return ip->i_##x;						\
}									\
static inline time64_t							\
inode_get_##x##_sec(const struct inode *ip)				\
{									\
	return ip->i_##x.tv_sec;					\
}									\
static inline long							\
inode_get_##x##_nsec(const struct inode *ip)				\
{									\
	return ip->i_##x.tv_nsec;					\
}									\
static inline struct timespec64						\
inode_set_##x##_to_ts(struct inode *ip, struct timespec64 ts)		\
{									\
	ip->i_##x = ts;							\
	return ts;							\
}

XPORT_INODE_TIME(atime)
XPORT_INODE_TIME(mtime)
XPORT_INODE_TIME(ctime)

/* Only for a mount with lazytime, which there is none of. */
#define inode_update_time(ip, type, flags)	((void)(ip), 0)
#define __mark_inode_dirty(ip, flags)		((void)(ip))

#define generic_fill_statx_atomic_writes(st, min, max, opt)		\
	((void)((st)->atomic_write_unit_min = (min),			\
	    (st)->atomic_write_unit_max = (max),			\
	    (st)->atomic_write_unit_max_opt = (opt)))

/*
 * Locks of a file
 */
#define I_MUTEX_NONDIR2			4
#define inode_lock(ip)			down_write(&(ip)->i_rwsem)
#define inode_lock_nested(ip, c)	down_write_nested(&(ip)->i_rwsem, c)
#define inode_unlock(ip)		up_write(&(ip)->i_rwsem)
#define inode_lock_shared(ip)		down_read(&(ip)->i_rwsem)
#define inode_unlock_shared(ip)		up_read(&(ip)->i_rwsem)

/*
 * I/O that goes past the cache.  The system counts it here; new I/O is kept
 * out by i_rwsem while somebody waits.
 */
#define inode_dio_begin(ip)	((void)atomic_inc(&(ip)->i_dio_count))
#define inode_dio_end		xport_inode_dio_end
#define inode_dio_wait		xport_inode_dio_wait

void	 inode_dio_end(struct inode *);
void	 inode_dio_wait(struct inode *);

#define inode_is_open_for_write(ip)	(atomic_read(&(ip)->i_writecount) > 0)

/* No leases on files or on their layout are given out. */
#define break_layout(ip, wait)		((void)(ip), 0)

/*
 * Mounts
 */
#define d_make_root		xport_d_make_root
#define sync_filesystem		xport_sync_filesystem
#define sync_inodes_sb		xport_sync_inodes_sb
#define kill_block_super	xport_kill_block_super
#define register_filesystem	xport_register_filesystem
#define unregister_filesystem	xport_unregister_filesystem

struct dentry *d_make_root(struct inode *);
int	 sync_filesystem(struct super_block *);
void	 sync_inodes_sb(struct super_block *);
void	 kill_block_super(struct super_block *);
int	 register_filesystem(struct file_system_type *);
int	 unregister_filesystem(struct file_system_type *);

#define sb_rdonly(sb)		(((sb)->s_flags & SB_RDONLY) != 0)

/* See SB_UNFROZEN. */
#define sb_start_intwrite(sb)	((void)(sb))
#define sb_end_intwrite(sb)	((void)(sb))
#define sb_start_pagefault(sb)	((void)(sb))
#define sb_end_pagefault(sb)	((void)(sb))
#define sb_start_write_trylock(sb)	((void)(sb), true)
#define sb_end_write(sb)	((void)(sb))

static inline void
super_set_uuid(struct super_block *sb, const u8 *uuid, unsigned int len)
{
	if (len <= sizeof(sb->s_uuid))
		memcpy(&sb->s_uuid, uuid, len);
}

#define super_set_sysfs_name_id(sb)	((void)(sb))

#include <linux/pagemap.h>
#include <linux/blkdev.h>
#include <linux/file.h>

#endif /* _PORT_LINUX_FS_H_ */
