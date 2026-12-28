/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Inodes: their life, their time stamps, and the way to the data the system
 * has cached.  See os_vfs.h.
 */

#include <linux/fs.h>
#include <linux/iversion.h>
#include <linux/minmax.h>
#include <linux/mm.h>
#include <linux/pagemap.h>

#include "xport.h"

struct mnt_idmap nop_mnt_idmap;

/*
 * Life of an inode
 */

void
inode_init_once(struct inode *ip)
{
	memset(ip, 0, sizeof(*ip));
	spin_lock_init(&ip->i_lock);
	init_rwsem(&ip->i_rwsem);
	init_rwsem(&ip->i_data.invalidate_lock);
	INIT_LIST_HEAD(&ip->i_sb_list);
}

/*
 * The locks are left alone: an inode XFS takes back into use may still be
 * looked at by somebody who found it before.
 */
int
inode_init_always_gfp(struct super_block *sb, struct inode *ip, gfp_t gfp)
{
	ip->i_sb = sb;
	ip->i_mapping = &ip->i_data;
	ip->i_data.host = ip;
	ip->i_data.a_ops = NULL;
	ip->i_data.gfp_mask = GFP_KERNEL;
	ip->i_data.min_order = 0;
	ip->i_data.stable_writes = false;
	ip->i_op = NULL;
	ip->i_fop = NULL;
	ip->i_flags = 0;
	ip->i_opflags = IOP_XATTR;
	ip->i_nlink = 1;
	ip->i_uid = GLOBAL_ROOT_UID;
	ip->i_gid = GLOBAL_ROOT_GID;
	ip->i_size = 0;
	ip->i_generation = 0;
	ip->i_rdev = 0;
	ip->i_private = NULL;
	ip->i_os = NULL;
	ip->i_os_busy = 0;
	ip->i_state = 0;
	atomic64_set(&ip->i_version, 0);
	atomic_set(&ip->i_dio_count, 0);
	atomic_set(&ip->i_writecount, 0);
	atomic_set(&ip->i_count, 1);
	return 0;
}

void
__destroy_inode(struct inode *ip)
{
	if (ip->i_os != NULL)
		os_panic("inode %ju still belongs to a file in use",
		    (uintmax_t)ip->i_ino);
}

void
inode_sb_list_add(struct inode *ip)
{
	struct super_block *sb = ip->i_sb;

	spin_lock(&sb->s_inode_list_lock);
	list_add(&ip->i_sb_list, &sb->s_inodes);
	spin_unlock(&sb->s_inode_list_lock);
}

static void
inode_sb_list_del(struct inode *ip)
{
	struct super_block *sb = ip->i_sb;

	spin_lock(&sb->s_inode_list_lock);
	list_del_init(&ip->i_sb_list);
	spin_unlock(&sb->s_inode_list_lock);
}

/*
 * Nobody waits for the flag: XFS keeps lookups away from an inode that is
 * being set up with a flag of its own.
 */
void
unlock_new_inode(struct inode *ip)
{
	spin_lock(&ip->i_lock);
	inode_state_clear(ip, I_NEW);
	spin_unlock(&ip->i_lock);
}

struct inode *
igrab(struct inode *ip)
{
	bool alive;

	spin_lock(&ip->i_lock);
	alive = (ip->i_state & I_FREEING) == 0;
	if (alive)
		atomic_inc(&ip->i_count);
	spin_unlock(&ip->i_lock);
	return alive ? ip : NULL;
}

/* I_FREEING is set, so nobody can get at the inode any more. */
static void
inode_evict(struct inode *ip)
{
	const struct super_operations *op = ip->i_sb->s_op;

	inode_sb_list_del(ip);
	op->evict_inode(ip);
	__destroy_inode(ip);
	op->destroy_inode(ip);
}

void
iput(struct inode *ip)
{
	if (ip == NULL || !atomic_dec_and_lock(&ip->i_count, &ip->i_lock))
		return;

	/*
	 * While the log is being recovered XFS wants to keep inodes until it
	 * calls evict_inodes().
	 */
	if (!ip->i_sb->s_op->drop_inode(ip)) {
		spin_unlock(&ip->i_lock);
		return;
	}
	inode_state_set(ip, I_FREEING);
	spin_unlock(&ip->i_lock);
	inode_evict(ip);
}

static bool
inode_unused(struct inode *ip)
{
	bool unused;

	spin_lock(&ip->i_lock);
	unused = atomic_read(&ip->i_count) == 0 &&
	    (ip->i_state & (I_FREEING | I_NEW)) == 0;
	if (unused)
		inode_state_set(ip, I_FREEING);
	spin_unlock(&ip->i_lock);
	return unused;
}

void
evict_inodes(struct super_block *sb)
{
	struct inode *ip, *next;
	LIST_HEAD(unused);

	spin_lock(&sb->s_inode_list_lock);
	list_for_each_entry_safe(ip, next, &sb->s_inodes, i_sb_list) {
		if (inode_unused(ip))
			list_move(&ip->i_sb_list, &unused);
	}
	spin_unlock(&sb->s_inode_list_lock);

	while (!list_empty(&unused))
		inode_evict(list_first_entry(&unused, struct inode,
		    i_sb_list));
}

void
xport_d_mark_dontcache(struct inode *ip)
{
	spin_lock(&ip->i_lock);
	inode_state_set(ip, I_DONTCACHE);
	spin_unlock(&ip->i_lock);
}

bool
xport_inode_dontcache(const struct inode *ip)
{
	return (inode_state_read_once(ip) & I_DONTCACHE) != 0;
}

void
xport_inode_open_write(struct inode *ip)
{
	atomic_inc(&ip->i_writecount);
}

void
xport_inode_close_write(struct inode *ip)
{
	atomic_dec(&ip->i_writecount);
}

/*
 * The system's object.  i_os_busy counts the calls in progress that use it.
 */

int
xport_inode_attach(struct inode *ip, struct os_vnode *vn)
{
	int error = 0;

	spin_lock(&ip->i_lock);
	if (ip->i_os != NULL)
		error = EBUSY;
	else
		ip->i_os = vn;
	spin_unlock(&ip->i_lock);
	return error;
}

static bool
inode_os_idle(struct inode *ip)
{
	bool idle;

	spin_lock(&ip->i_lock);
	idle = ip->i_os_busy == 0;
	spin_unlock(&ip->i_lock);
	return idle;
}

void
xport_inode_detach(struct inode *ip)
{
	spin_lock(&ip->i_lock);
	ip->i_os = NULL;
	spin_unlock(&ip->i_lock);
	wait_var_event(&ip->i_os_busy, inode_os_idle(ip));
}

struct os_vnode *
xport_inode_vnode(struct inode *ip)
{
	return READ_ONCE(ip->i_os);
}

struct os_vnode *
xport_inode_enter(struct inode *ip)
{
	struct os_vnode *vn;

	spin_lock(&ip->i_lock);
	vn = ip->i_os;
	if (vn != NULL)
		ip->i_os_busy++;
	spin_unlock(&ip->i_lock);
	return vn;
}

/* The caller has a reference to the inode, so it outlives the wakeup. */
void
xport_inode_exit(struct inode *ip)
{
	bool last;

	spin_lock(&ip->i_lock);
	last = --ip->i_os_busy == 0;
	spin_unlock(&ip->i_lock);
	if (last)
		wake_up_var(&ip->i_os_busy);
}

/*
 * Cached data.  Linux gives the last byte of a range, or -1 for all the rest;
 * the system is given the end.
 */
static int64_t
range_end(loff_t last)
{
	return last < 0 || last == INT64_MAX ? OS_VN_EOF : last + 1;
}

int
filemap_write_and_wait_range(struct address_space *m, loff_t first,
    loff_t last)
{
	struct os_vnode *vn = xport_inode_enter(m->host);
	int error;

	if (vn == NULL)
		return 0;
	error = os_vn_sync(vn, first, range_end(last));
	xport_inode_exit(m->host);
	return -error;
}

int
invalidate_inode_pages2_range(struct address_space *m, pgoff_t first,
    pgoff_t last)
{
	struct os_vnode *vn = xport_inode_enter(m->host);
	int64_t end = OS_VN_EOF;
	int error;

	if (vn == NULL)
		return 0;
	if (last < (pgoff_t)(INT64_MAX >> PAGE_SHIFT))
		end = ((int64_t)last + 1) << PAGE_SHIFT;
	error = os_vn_invalidate(vn, (int64_t)first << PAGE_SHIFT, end);
	xport_inode_exit(m->host);
	return -error;
}

void
truncate_pagecache_range(struct inode *ip, loff_t first, loff_t last)
{
	struct os_vnode *vn = xport_inode_enter(ip);

	if (vn == NULL)
		return;
	os_vn_discard(vn, first, range_end(last));
	xport_inode_exit(ip);
}

void
truncate_setsize(struct inode *ip, loff_t size)
{
	struct os_vnode *vn;
	loff_t old = i_size_read(ip);

	i_size_write(ip, size);
	vn = xport_inode_enter(ip);
	if (vn == NULL)
		return;
	os_vn_setsize(vn, size);
	if (size < old)
		os_vn_discard(vn, size, OS_VN_EOF);
	xport_inode_exit(ip);
}

void
filemap_flush(struct address_space *m)
{
	struct os_vnode *vn = xport_inode_enter(m->host);

	if (vn == NULL)
		return;
	os_vn_flush(vn);
	xport_inode_exit(m->host);
}

/* The system does not tell dirty data from data being written. */
bool
mapping_tagged(struct address_space *m, int tag)
{
	struct os_vnode *vn = xport_inode_enter(m->host);
	bool dirty;

	if (vn == NULL)
		return false;
	dirty = os_vn_dirty(vn);
	xport_inode_exit(m->host);
	return dirty;
}

/* In the order of their addresses, so that two callers cannot deadlock. */
void
filemap_invalidate_lock_two(struct address_space *a, struct address_space *b)
{
	if ((uintptr_t)a > (uintptr_t)b)
		swap(a, b);
	if (a != NULL)
		down_write(&a->invalidate_lock);
	if (b != NULL && a != b)
		down_write_nested(&b->invalidate_lock, 1);
}

void
filemap_invalidate_unlock_two(struct address_space *a,
    struct address_space *b)
{
	if (a != NULL)
		up_write(&a->invalidate_lock);
	if (b != NULL && a != b)
		up_write(&b->invalidate_lock);
}

void
inode_dio_end(struct inode *ip)
{
	if (atomic_dec_and_test(&ip->i_dio_count))
		wake_up_var(&ip->i_dio_count);
}

void
inode_dio_wait(struct inode *ip)
{
	wait_var_event(&ip->i_dio_count, atomic_read(&ip->i_dio_count) == 0);
}

/*
 * Time stamps, limited to what the disk can hold.
 */
static struct timespec64
clamp_time(const struct super_block *sb, struct timespec64 ts)
{
	if (ts.tv_sec < sb->s_time_min) {
		ts.tv_sec = sb->s_time_min;
		ts.tv_nsec = 0;
	} else if (ts.tv_sec >= sb->s_time_max) {
		ts.tv_sec = sb->s_time_max;
		ts.tv_nsec = 0;
	}
	return ts;
}

struct timespec64
current_time(struct inode *ip)
{
	struct timespec64 ts;
	uint32_t nsec;

	os_realtime(&ts.tv_sec, &nsec);
	ts.tv_nsec = nsec;
	return clamp_time(ip->i_sb, ts);
}

struct timespec64
inode_set_ctime_current(struct inode *ip)
{
	return inode_set_ctime_to_ts(ip, current_time(ip));
}

void
fill_mg_cmtime(struct kstat *st, u32 mask, struct inode *ip)
{
	st->mtime = inode_get_mtime(ip);
	st->ctime = inode_get_ctime(ip);
	if (mask & STATX_CHANGE_COOKIE) {
		st->change_cookie = inode_query_iversion(ip);
		st->result_mask |= STATX_CHANGE_COOKIE;
	}
}

/*
 * The change counter.  See linux/iversion.h.
 */
static u64
version_cmpxchg(struct inode *ip, u64 old, u64 new)
{
	return cmpxchg(&ip->i_version.counter, (int64_t)old, (int64_t)new);
}

u64
inode_query_iversion(struct inode *ip)
{
	u64 v = atomic64_read(&ip->i_version);
	u64 old;

	while ((v & XPORT_IVERSION_SEEN) == 0) {
		old = version_cmpxchg(ip, v, v | XPORT_IVERSION_SEEN);
		if (old == v)
			break;
		v = old;
	}
	return v >> 1;
}

bool
inode_maybe_inc_iversion(struct inode *ip, bool force)
{
	u64 v, old;

	/* Whoever looks next must see what was changed before this. */
	smp_mb();
	v = atomic64_read(&ip->i_version);
	while (force || (v & XPORT_IVERSION_SEEN) != 0) {
		old = version_cmpxchg(ip, v, ((v >> 1) + 1) << 1);
		if (old == v)
			return true;
		v = old;
	}
	return false;
}

/*
 * Owner and mode
 */
void
inode_init_owner(const struct mnt_idmap *m, struct inode *ip,
    const struct inode *dir, umode_t mode)
{
	inode_fsuid_set(ip, m);
	ip->i_gid = mapped_fsgid(m, NULL);
	if (dir != NULL && (dir->i_mode & S_ISGID) != 0) {
		ip->i_gid = dir->i_gid;
		if (S_ISDIR(mode))
			mode |= S_ISGID;
	}
	ip->i_mode = mode;
}

/* Only a member of the group may make a file run with it. */
static umode_t
drop_setgid(umode_t mode, uint32_t gid)
{
	if ((mode & S_ISGID) != 0 && !os_cred_in_group(gid) &&
	    !os_cred_has(OS_PRIV_SETID))
		mode &= ~S_ISGID;
	return mode;
}

int
setattr_prepare(const struct mnt_idmap *m, struct dentry *d, struct iattr *a)
{
	struct inode *ip = d_inode(d);

	if (a->ia_valid & ATTR_SIZE) {
		if (a->ia_size < 0)
			return -EINVAL;
		if (a->ia_size > ip->i_sb->s_maxbytes)
			return -EFBIG;
	}
	if (a->ia_valid & ATTR_MODE)
		a->ia_mode = drop_setgid(a->ia_mode,
		    (a->ia_valid & ATTR_GID) ? a->ia_vfsgid.val :
		    i_gid_read(ip));
	return 0;
}

void
setattr_copy(const struct mnt_idmap *m, struct inode *ip,
    const struct iattr *a)
{
	if (a->ia_valid & ATTR_UID)
		i_uid_write(ip, a->ia_vfsuid.val);
	if (a->ia_valid & ATTR_GID)
		i_gid_write(ip, a->ia_vfsgid.val);
	if (a->ia_valid & ATTR_MODE)
		ip->i_mode = a->ia_mode;
	if (a->ia_valid & ATTR_ATIME)
		inode_set_atime_to_ts(ip, clamp_time(ip->i_sb, a->ia_atime));
	if (a->ia_valid & ATTR_MTIME)
		inode_set_mtime_to_ts(ip, clamp_time(ip->i_sb, a->ia_mtime));
	if (a->ia_valid & ATTR_CTIME)
		inode_set_ctime_to_ts(ip, clamp_time(ip->i_sb, a->ia_ctime));
}

int
remap_verify_area(struct file *f, loff_t pos, loff_t len, bool write)
{
	if (pos < 0 || len < 0 || len > INT64_MAX - pos)
		return -EINVAL;
	return 0;
}

int
generic_write_check_limits(struct file *f, loff_t pos, loff_t *len)
{
	loff_t limit = file_inode(f)->i_sb->s_maxbytes;

	if (pos >= limit)
		return -EFBIG;
	if (*len > limit - pos)
		*len = limit - pos;
	return 0;
}

/*
 * Reading and writing
 */
ssize_t
generic_write_checks(struct kiocb *iocb, struct iov_iter *from)
{
	loff_t n = iov_iter_count(from);
	int error;

	if (n == 0)
		return 0;
	if (iocb->ki_flags & IOCB_APPEND)
		iocb->ki_pos = i_size_read(file_inode(iocb->ki_filp));
	if (iocb->ki_pos < 0)
		return -EINVAL;
	error = generic_write_check_limits(iocb->ki_filp, iocb->ki_pos, &n);
	if (error != 0)
		return error;
	iov_iter_truncate(from, n);
	return n;
}

/* ki_pos is after what was written. */
ssize_t
generic_write_sync(struct kiocb *iocb, ssize_t written)
{
	struct file *f = iocb->ki_filp;
	struct inode *ip = file_inode(f);
	bool all = (iocb->ki_flags & IOCB_SYNC) != 0 || IS_SYNC(ip);
	int error;

	if (!all && (iocb->ki_flags & IOCB_DSYNC) == 0)
		return written;
	error = ip->i_fop->fsync(f, iocb->ki_pos - written, iocb->ki_pos - 1,
	    !all);
	return error != 0 ? error : written;
}

ssize_t
generic_file_read_iter(struct kiocb *iocb, struct iov_iter *to)
{
	struct inode *ip = file_inode(iocb->ki_filp);
	loff_t size = i_size_read(ip);
	struct os_vnode *vn;
	size_t done = 0;
	int error;

	if (iocb->ki_pos < 0)
		return -EINVAL;
	if (iocb->ki_pos >= size)
		return 0;
	iov_iter_truncate(to, size - iocb->ki_pos);
	vn = xport_inode_enter(ip);
	if (WARN_ON_ONCE(vn == NULL))
		return -EIO;
	error = os_vn_read(vn, to->uio, iocb->ki_pos, iov_iter_count(to),
	    &done);
	xport_inode_exit(ip);
	file_accessed(iocb->ki_filp);
	iocb->ki_pos += done;
	return done > 0 ? (ssize_t)done : -error;
}

/*
 * Time stamps change with every write, but it is too much to log each of
 * them.  Linux takes the time of the last clock tick; this is about as long.
 */
#define TIME_STEP	4000000		/* nanoseconds */

static bool
time_is_near(struct timespec64 a, struct timespec64 now)
{
	int64_t sec = now.tv_sec - a.tv_sec;

	if (sec < 0 || sec > 1)
		return false;
	sec = sec * NSEC_PER_SEC + now.tv_nsec - a.tv_nsec;
	return sec >= 0 && sec < TIME_STEP;
}

int
file_update_time(struct file *f)
{
	struct inode *ip = file_inode(f);
	struct timespec64 now = current_time(ip);

	if (IS_NOCMTIME(ip) || (f->f_mode & FMODE_NOCMTIME) != 0)
		return 0;
	if (time_is_near(inode_get_mtime(ip), now) &&
	    time_is_near(inode_get_ctime(ip), now))
		return 0;
	return ip->i_op->update_time(ip, FS_UPD_CMTIME, 0);
}

int
file_modified(struct file *f)
{
	int error = file_remove_privs(f);

	return error != 0 ? error : file_update_time(f);
}

/*
 * The time of the last access is kept as far as programs need it that want to
 * know whether a file has been read since it was changed, and to a day.
 */
void
file_accessed(struct file *f)
{
	struct inode *ip = file_inode(f);
	struct timespec64 at = inode_get_atime(ip);

	if ((ip->i_sb->s_flags & (SB_RDONLY | SB_NOATIME)) != 0 ||
	    (ip->i_flags & S_NOATIME) != 0)
		return;
	if (at.tv_sec > inode_get_mtime_sec(ip) &&
	    at.tv_sec > inode_get_ctime_sec(ip) &&
	    current_time(ip).tv_sec - at.tv_sec < 24 * 60 * 60)
		return;
	(void)ip->i_op->update_time(ip, FS_UPD_ATIME, 0);
}

loff_t
vfs_setpos(struct file *f, loff_t pos, loff_t max)
{
	return pos < 0 || pos > max ? -EINVAL : pos;
}

loff_t
generic_file_llseek(struct file *f, loff_t pos, int whence)
{
	return -EINVAL;
}

/*
 * Sharing blocks.  Both files are locked against everything, and *len may be
 * 0 for all there is.  A range that does not end with a block must end with the
 * file it is from, and be the new end of the other, whose old data would show
 * in the rest of the block otherwise.
 */
static int
clone_range(const struct inode *in, loff_t pos_in, const struct inode *out,
    loff_t pos_out, loff_t *lenp)
{
	loff_t size = i_size_read(in), mask = (loff_t)i_blocksize(in) - 1;
	loff_t len = *lenp;

	if (((pos_in | pos_out) & mask) != 0 || pos_in > size)
		return -EINVAL;
	if (len == 0)
		len = size - pos_in;
	if (len > size - pos_in || len > INT64_MAX - pos_out)
		return -EINVAL;
	if (pos_out + len > out->i_sb->s_maxbytes)
		return -EFBIG;
	if ((len & mask) != 0 &&
	    (pos_in + len != size || pos_out + len < i_size_read(out)))
		return -EINVAL;
	if (in == out && pos_in < pos_out + len && pos_out < pos_in + len)
		return -EINVAL;
	*lenp = len;
	return 0;
}

int
generic_remap_file_range_prep(struct file *in, loff_t pos_in,
    struct file *out, loff_t pos_out, loff_t *len, unsigned int flags)
{
	struct inode *from = file_inode(in), *to = file_inode(out);
	int error;

	if (flags & REMAP_FILE_DEDUP)
		return -EOPNOTSUPP;	/* needs both to be compared */
	if (IS_IMMUTABLE(to) || IS_SWAPFILE(from) || IS_SWAPFILE(to))
		return IS_IMMUTABLE(to) ? -EPERM : -ETXTBSY;
	if (!S_ISREG(from->i_mode) || !S_ISREG(to->i_mode))
		return -EINVAL;
	error = clone_range(from, pos_in, to, pos_out, len);
	if (error != 0 || *len == 0)
		return error;

	inode_dio_wait(from);
	if (from != to)
		inode_dio_wait(to);
	error = filemap_write_and_wait_range(from->i_mapping, pos_in,
	    pos_in + *len - 1);
	if (error == 0)
		error = filemap_write_and_wait_range(to->i_mapping, pos_out,
		    pos_out + *len - 1);
	return error != 0 ? error : file_modified(out);
}

/* The set group id bit only means that if the group may run the file. */
static umode_t
setid_bits(const struct inode *ip)
{
	umode_t bits = ip->i_mode & S_ISUID;

	if ((ip->i_mode & (S_ISGID | S_IXGRP)) == (S_ISGID | S_IXGRP))
		bits |= S_ISGID;
	return bits;
}

/* i_rwsem is held for writing. */
int
file_remove_privs(struct file *f)
{
	struct inode *ip = file_inode(f);
	umode_t bits = setid_bits(ip);
	struct dentry d;
	struct iattr a;

	if (bits == 0 || os_cred_has(OS_PRIV_SETID))
		return 0;
	memset(&d, 0, sizeof(d));
	d.d_inode = ip;
	d.d_sb = ip->i_sb;
	memset(&a, 0, sizeof(a));
	a.ia_valid = ATTR_MODE;
	a.ia_mode = ip->i_mode & ~bits;
	return ip->i_op->setattr(&nop_mnt_idmap, &d, &a);
}

void
kfree_link(void *p)
{
	kfree(p);
}
