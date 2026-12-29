/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Operations on one file, put into the words of the system.
 */

#include <linux/err.h>
#include <linux/errno.h>
#include <linux/falloc.h>
#include <linux/fs.h>
#include <linux/kernel.h>
#include <linux/limits.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/writeback.h>

#include "xport.h"

static void
dentry_of(struct dentry *d, struct inode *ip)
{
	memset(d, 0, sizeof(*d));
	d->d_inode = ip;
	d->d_sb = ip->i_sb;
}

/* An open file for one call.  d has to live as long. */
static void
file_of(struct file *f, struct dentry *d, struct inode *ip, unsigned int mode)
{
	dentry_of(d, ip);
	memset(f, 0, sizeof(*f));
	f->f_mode = mode;
	f->f_path.dentry = d;
	f->f_inode = ip;
	f->f_mapping = ip->i_mapping;
}

/* What the flags of a file forbid whoever has been allowed to write. */
static int
check_change(const struct inode *ip, bool append)
{
	if (sb_rdonly(ip->i_sb))
		return EROFS;
	if (IS_IMMUTABLE(ip) || (IS_APPEND(ip) && !append))
		return EPERM;
	return 0;
}

int
xport_readdir(struct inode *dir, struct dir_context *ctx)
{
	struct dentry d;
	struct file f;
	int error;

	if (!S_ISDIR(dir->i_mode))
		return ENOTDIR;
	file_of(&f, &d, dir, FMODE_READ);
	inode_lock_shared(dir);
	error = dir->i_fop->iterate_shared(&f, ctx);
	file_accessed(&f);
	inode_unlock_shared(dir);
	return xport_errno_out(error);
}

int
xport_getattr(struct inode *ip, struct kstat *st)
{
	struct dentry d;
	struct path path;

	dentry_of(&d, ip);
	path.mnt = NULL;
	path.dentry = &d;
	memset(st, 0, sizeof(*st));
	return xport_errno_out(ip->i_op->getattr(&nop_mnt_idmap, &path, st,
	    STATX_BASIC_STATS | STATX_BTIME, 0));
}

int
xport_readlink(struct inode *ip, char **targetp)
{
	struct delayed_call done;
	struct dentry d;
	const char *target;

	if (!S_ISLNK(ip->i_mode))
		return EINVAL;
	dentry_of(&d, ip);
	memset(&done, 0, sizeof(done));
	target = ip->i_op->get_link(&d, ip, &done);
	if (IS_ERR(target))
		return xport_errno_out(PTR_ERR(target));
	*targetp = kstrdup(target, GFP_KERNEL);
	do_delayed_call(&done);
	xport_accessed(ip);
	return *targetp == NULL ? ENOMEM : 0;
}

/*
 * The handler for a name, and the name without the prefix.
 */
static const struct xattr_handler *
find_handler(struct super_block *sb, const char **namep)
{
	const struct xattr_handler * const *hp;
	size_t len;

	for (hp = sb->s_xattr; *hp != NULL; hp++) {
		len = strlen((*hp)->prefix);
		if (strncmp(*namep, (*hp)->prefix, len) == 0 &&
		    (*namep)[len] != '\0') {
			*namep += len;
			return *hp;
		}
	}
	return NULL;
}

/* n is a length or a negative errno; space is what the caller offered. */
static int
xattr_result(ssize_t n, size_t *size)
{
	if (n < 0)
		return xport_errno_out(n);
	*size = n;
	return 0;
}

int
xport_getxattr(struct inode *ip, const char *name, void *buf, size_t *size)
{
	const struct xattr_handler *h = find_handler(ip->i_sb, &name);
	struct dentry d;

	if (h == NULL)
		return EOPNOTSUPP;
	dentry_of(&d, ip);
	return xattr_result(h->get(h, &d, ip, name, buf, *size), size);
}

int
xport_listxattr(struct inode *ip, char *buf, size_t *size)
{
	struct dentry d;

	dentry_of(&d, ip);
	return xattr_result(ip->i_op->listxattr(&d, buf, *size), size);
}

int
xport_setxattr(struct inode *ip, const char *name, const void *value,
    size_t size, int flags)
{
	const struct xattr_handler *h = find_handler(ip->i_sb, &name);
	struct dentry d;
	int error;

	if (h == NULL)
		return EOPNOTSUPP;
	/* Linux has no user attributes on others, and would not show them. */
	if (h->flags == 0 && !S_ISREG(ip->i_mode) && !S_ISDIR(ip->i_mode))
		return EPERM;
	if (strlen(name) > XATTR_NAME_MAX)
		return ERANGE;
	if (size > XATTR_SIZE_MAX)
		return E2BIG;

	dentry_of(&d, ip);
	inode_lock(ip);
	error = check_change(ip, false);
	if (error == 0)
		error = xport_errno_out(h->set(h, &nop_mnt_idmap, &d, ip, name,
		    value, value != NULL ? size : 0,
		    value != NULL ? flags : XATTR_REPLACE));
	inode_unlock(ip);
	return error;
}

static void
setattr_times(struct inode *ip, struct iattr *a)
{
	struct timespec64 now = current_time(ip);

	a->ia_ctime = now;
	a->ia_valid |= ATTR_CTIME;
	if (!(a->ia_valid & ATTR_ATIME_SET))
		a->ia_atime = now;
	if (!(a->ia_valid & ATTR_MTIME_SET))
		a->ia_mtime = now;
}

/* XFS changes the size by itself, and wants nothing else to change with it. */
static int
setattr_size(struct inode *ip, struct dentry *d, const struct iattr *a)
{
	struct iattr size;
	struct dentry fd;
	struct file f;
	int error;

	if (S_ISDIR(ip->i_mode))
		return -EISDIR;
	if (!S_ISREG(ip->i_mode))
		return -EINVAL;
	file_of(&f, &fd, ip, FMODE_WRITE);
	error = file_remove_privs(&f);
	if (error != 0)
		return error;
	memset(&size, 0, sizeof(size));
	size.ia_valid = ATTR_SIZE | ATTR_CTIME | ATTR_MTIME;
	size.ia_size = a->ia_size;
	size.ia_ctime = size.ia_mtime = a->ia_ctime;
	return ip->i_op->setattr(&nop_mnt_idmap, d, &size);
}

int
xport_setattr(struct inode *ip, struct iattr *a)
{
	struct dentry d;
	int error;

	dentry_of(&d, ip);
	inode_lock(ip);
	error = check_change(ip, false);
	if (error != 0)
		goto out;
	setattr_times(ip, a);
	if (a->ia_valid & ATTR_SIZE)
		error = xport_errno_out(setattr_size(ip, &d, a));
	a->ia_valid &= ~ATTR_SIZE;
	if (error == 0 && (a->ia_valid & ~ATTR_CTIME) != 0)
		error = xport_errno_out(ip->i_op->setattr(&nop_mnt_idmap, &d,
		    a));
out:
	inode_unlock(ip);
	return error;
}

/*
 * Data
 */

/* n is what was moved or a negative errno. */
static int
io_result(ssize_t n, size_t *done)
{
	*done = n > 0 ? n : 0;
	return n < 0 ? xport_errno_out(n) : 0;
}

int
xport_read(struct inode *ip, struct os_uio *uio, loff_t *pos, size_t len,
    size_t *done)
{
	struct iov_iter to = { .uio = uio, .count = len };
	struct dentry d;
	struct file f;
	struct kiocb iocb = { .ki_filp = &f, .ki_pos = *pos };
	int error;

	*done = 0;
	if (!S_ISREG(ip->i_mode))
		return EINVAL;
	iov_iter_truncate(&to, MAX_RW_COUNT);
	file_of(&f, &d, ip, FMODE_READ);
	error = io_result(ip->i_fop->read_iter(&iocb, &to), done);
	*pos = iocb.ki_pos;
	return error;
}

static int
iocb_flags(int flags)
{
	int f = 0;

	if (flags & XPORT_IO_APPEND)
		f |= IOCB_APPEND;
	if (flags & (XPORT_IO_DSYNC | XPORT_IO_SYNC))
		f |= IOCB_DSYNC;
	if (flags & XPORT_IO_SYNC)
		f |= IOCB_SYNC;
	return f;
}

int
xport_write(struct inode *ip, struct os_uio *uio, loff_t *pos, size_t len,
    int flags, size_t *done)
{
	struct iov_iter from = { .uio = uio, .count = len };
	struct dentry d;
	struct file f;
	struct kiocb iocb = {
		.ki_filp = &f,
		.ki_pos	= *pos,
		.ki_flags = iocb_flags(flags)
	};
	int error;

	*done = 0;
	if (!S_ISREG(ip->i_mode))
		return EINVAL;
	error = check_change(ip, (flags & XPORT_IO_APPEND) != 0);
	if (error != 0)
		return error;
	iov_iter_truncate(&from, MAX_RW_COUNT);
	file_of(&f, &d, ip, FMODE_WRITE);
	error = io_result(ip->i_fop->write_iter(&iocb, &from), done);
	*pos = iocb.ki_pos;
	return error;
}

int
xport_write_fault(struct inode *ip, loff_t pos, size_t len,
    int (*ready)(void *), void *arg)
{
	struct dentry d;
	struct file f;
	struct vm_area_desc desc = { .file = &f };
	struct vm_area_struct vma = { .vm_file = &f, .vm_flags = VM_SHARED };
	struct vm_fault vmf = {
		.vma	= &vma,
		.flags	= FAULT_FLAG_WRITE,
		.pos	= pos,
		.len	= len,
		.ready	= ready,
		.arg	= arg
	};
	vm_fault_t ret;
	int error;

	if (!S_ISREG(ip->i_mode))
		return EFAULT;
	error = check_change(ip, false);
	if (error != 0)
		return error;
	file_of(&f, &d, ip, FMODE_READ | FMODE_WRITE);
	error = ip->i_fop->mmap_prepare(&desc);
	if (error != 0)
		return xport_errno_out(error);
	ret = desc.vm_ops->page_mkwrite(&vmf);
	if (ret & VM_FAULT_ERROR)
		return xport_errno_out(vmf.error);
	if (ret & VM_FAULT_NOPAGE)
		return EAGAIN;
	return (ret & VM_FAULT_SIGBUS) ? EFAULT : 0;
}

void
xport_read_fault_enter(struct inode *ip)
{
	down_read(&ip->i_mapping->invalidate_lock);
}

void
xport_read_fault_exit(struct inode *ip)
{
	up_read(&ip->i_mapping->invalidate_lock);
}

int
xport_writeback(struct inode *ip, struct xport_wb **wbs, unsigned int n)
{
	struct writeback_control wbc = { .wbs = wbs, .nwbs = n };

	return xport_errno_out(ip->i_mapping->a_ops->writepages(ip->i_mapping,
	    &wbc));
}

/*
 * Files that are neither regular nor directories have no operation for it.
 * They change seldom, so write all there is.
 */
int
xport_fsync(struct inode *ip, loff_t start, loff_t end, bool dataonly)
{
	struct dentry d;
	struct file f;

	if (sb_rdonly(ip->i_sb))
		return 0;
	if (ip->i_fop == NULL || ip->i_fop->fsync == NULL)
		return xport_errno_out(ip->i_sb->s_op->sync_fs(ip->i_sb, 1));
	if (start < 0 || end <= start)
		return EINVAL;
	file_of(&f, &d, ip, FMODE_WRITE);
	return xport_errno_out(ip->i_fop->fsync(&f, start,
	    end == OS_VN_EOF ? end : end - 1, dataonly));
}

int
xport_fallocate(struct inode *ip, int mode, loff_t pos, loff_t len)
{
	struct dentry d;
	struct file f;
	int error;

	if (!S_ISREG(ip->i_mode))
		return S_ISDIR(ip->i_mode) ? EISDIR : ENODEV;
	if (pos < 0 || len <= 0)
		return EINVAL;
	if (len > ip->i_sb->s_maxbytes - pos)
		return EFBIG;
	error = check_change(ip, (mode & ~FALLOC_FL_KEEP_SIZE) == 0);
	if (error != 0)
		return error;
	if (IS_SWAPFILE(ip))
		return ETXTBSY;
	file_of(&f, &d, ip, FMODE_WRITE);
	return xport_errno_out(ip->i_fop->fallocate(&f, mode, pos, len));
}

int
xport_clone(struct inode *from, loff_t from_pos, struct inode *to,
    loff_t to_pos, loff_t len)
{
	struct dentry fd, td;
	struct file ff, tf;
	loff_t n;
	int error;

	if (from->i_sb != to->i_sb)
		return EXDEV;
	if (!S_ISREG(from->i_mode) || !S_ISREG(to->i_mode))
		return EINVAL;
	if (remap_verify_area(NULL, from_pos, len, false) != 0 ||
	    remap_verify_area(NULL, to_pos, len, true) != 0)
		return EINVAL;
	error = check_change(to, false);
	if (error != 0)
		return error;
	file_of(&ff, &fd, from, FMODE_READ);
	file_of(&tf, &td, to, FMODE_WRITE);
	n = to->i_fop->remap_file_range(&ff, from_pos, &tf, to_pos, len, 0);
	return n < 0 ? xport_errno_out(n) : 0;
}

int
xport_seek(struct inode *ip, loff_t *pos, bool data)
{
	struct dentry d;
	struct file f;
	loff_t n;

	if (!S_ISREG(ip->i_mode))
		return EINVAL;
	file_of(&f, &d, ip, FMODE_READ);
	n = ip->i_fop->llseek(&f, *pos, data ? SEEK_DATA : SEEK_HOLE);
	if (n < 0)
		return xport_errno_out(n);
	*pos = n;
	return 0;
}

void
xport_accessed(struct inode *ip)
{
	struct dentry d;
	struct file f;

	file_of(&f, &d, ip, FMODE_READ);
	file_accessed(&f);
}

void
xport_release(struct inode *ip, bool written)
{
	struct dentry d;
	struct file f;

	if (!S_ISREG(ip->i_mode))
		return;
	file_of(&f, &d, ip, written ? FMODE_WRITE : FMODE_READ);
	(void)ip->i_fop->release(ip, &f);
}
