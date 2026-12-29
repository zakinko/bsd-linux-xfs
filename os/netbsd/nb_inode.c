/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The half of the vnode layer that knows what an inode looks like.  See
 * nb_xfs.h.
 */

#include <asm/byteorder.h>
#include <linux/errno.h>
#include <linux/falloc.h>
#include <linux/kdev_t.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/stat.h>
#include <linux/statfs.h>

#include "xport.h"
#include "nb_xfs.h"

/*
 * Mounts
 */
int
nb_super_mount(struct os_bdev *bdev, struct os_mount *mnt,
    const char *options, uint64_t dev, bool readonly, bool noatime,
    struct super_block **sbp)
{
	const struct xport_mount_args args = {
		.bdev		= bdev,
		.mnt		= mnt,
		.options	= options,
		.dev		= dev,
		.readonly	= readonly,
		.noatime	= noatime
	};

	return xport_mount(&args, sbp);
}

int
nb_super_space(struct super_block *sb, struct nb_space *sp)
{
	struct kstatfs st;
	int error;

	memset(&st, 0, sizeof(st));
	error = sb->s_op->statfs(sb->s_root, &st);
	if (error != 0)
		return xport_errno_out(error);
	sp->bsize = st.f_bsize;
	sp->blocks = st.f_blocks;
	sp->bfree = st.f_bfree;
	sp->bavail = st.f_bavail;
	sp->files = st.f_files;
	sp->ffree = st.f_ffree;
	return 0;
}

uint64_t
nb_super_rootino(struct super_block *sb)
{
	return d_inode(sb->s_root)->i_ino;
}

/*
 * Inodes
 */
void
nb_inode_hold(struct inode *ip)
{
	ihold(ip);
}

void
nb_inode_rele(struct inode *ip)
{
	iput(ip);
}

uint64_t
nb_inode_ino(struct inode *ip)
{
	return ip->i_ino;
}

static struct nb_time
time_out(struct timespec64 ts)
{
	return (struct nb_time){ .sec = ts.tv_sec, .nsec = ts.tv_nsec };
}

/* What is at hand without asking XFS. */
void
nb_inode_attr(struct inode *ip, struct nb_attr *a)
{
	memset(a, 0, sizeof(*a));
	a->ino = ip->i_ino;
	a->size = i_size_read(ip);
	a->mode = ip->i_mode;
	a->nlink = ip->i_nlink;
	a->uid = i_uid_read(ip);
	a->gid = i_gid_read(ip);
	a->rmajor = MAJOR(ip->i_rdev);
	a->rminor = MINOR(ip->i_rdev);
	a->gen = ip->i_generation;
}

int
nb_inode_getattr(struct inode *ip, struct nb_attr *a)
{
	struct kstat st;
	int error;

	nb_inode_attr(ip, a);
	error = xport_getattr(ip, &st);
	if (error != 0)
		return error;
	a->mode = st.mode;
	a->size = st.size;
	a->blocks = st.blocks;
	a->change = st.change_cookie;
	a->atime = time_out(st.atime);
	a->mtime = time_out(st.mtime);
	a->ctime = time_out(st.ctime);
	a->btime = time_out(st.btime);
	a->nlink = st.nlink;
	a->uid = st.uid.val;
	a->gid = st.gid.val;
	a->blksize = st.blksize;
	a->immutable = (st.attributes & STATX_ATTR_IMMUTABLE) != 0;
	a->append = (st.attributes & STATX_ATTR_APPEND) != 0;
	a->nodump = (st.attributes & STATX_ATTR_NODUMP) != 0;
	return 0;
}

int
nb_inode_map(struct inode *ip, uint64_t pos, uint64_t len, struct nb_map *m)
{
	struct iomap map;
	uint64_t off;
	int error;

	if (pos > INT64_MAX)
		return EINVAL;
	error = xport_read_map(ip, pos, len, &map);
	if (error != 0)
		return error;
	off = pos - map.offset;
	m->length = map.length - off;
	m->bdev = NULL;
	m->disk = 0;
	if (map.type == IOMAP_MAPPED) {
		m->bdev = map.bdev->bd_os;
		m->disk = map.addr + off;
	}
	return 0;
}

struct nb_dir {
	struct dir_context	 ctx;
	nb_dirent_fn		*fn;
	void			*arg;
};

static bool
dir_actor(struct dir_context *ctx, const char *name, int len, loff_t pos,
    u64 ino, unsigned int type)
{
	struct nb_dir *d = container_of(ctx, struct nb_dir, ctx);

	return (*d->fn)(d->arg, name, len, pos, ino, type);
}

int
nb_inode_readdir(struct inode *ip, uint64_t *pos, nb_dirent_fn *fn, void *arg)
{
	struct nb_dir d = {
		.ctx	= { .actor = dir_actor, .pos = *pos },
		.fn	= fn,
		.arg	= arg
	};
	int error;

	error = xport_readdir(ip, &d.ctx);
	*pos = d.ctx.pos;
	return error;
}

/*
 * What Linux keeps in this attribute: a count, and then for each entry a tag,
 * an id, permissions and padding, all big endian.
 */
static const char *
acl_name(bool dflt)
{
	return dflt ? "trusted.SGI_ACL_DEFAULT" : "trusted.SGI_ACL_FILE";
}

struct disk_ace {
	__be32	tag;
	__be32	id;
	__be16	perm;
	__be16	pad;
};

struct disk_acl {
	__be32		count;
	struct disk_ace	ace[];
};

static int
acl_decode(const struct disk_acl *d, size_t len, struct nb_ace *a,
    unsigned int max, unsigned int *countp)
{
	const unsigned int n = len < sizeof(*d) ? 0 : be32_to_cpu(d->count);
	unsigned int i;

	if (n > max)
		return EFBIG;
	if (n == 0 || len != sizeof(*d) + n * sizeof(d->ace[0]))
		return EIO;
	for (i = 0; i < n; i++) {
		a[i].tag = be32_to_cpu(d->ace[i].tag);
		a[i].id = be32_to_cpu(d->ace[i].id);
		a[i].perm = be16_to_cpu(d->ace[i].perm);
	}
	*countp = n;
	return 0;
}

/*
 * A file without a list has zero entries.  dflt is for the list that the files
 * made in a directory get.
 */
int
nb_inode_acl(struct inode *ip, bool dflt, struct nb_ace *a, unsigned int max,
    unsigned int *countp)
{
	const char *name = acl_name(dflt);
	struct disk_acl *d;
	size_t len = 0;
	int error;

	*countp = 0;
	error = xport_getxattr(ip, name, NULL, &len);
	if (error == XPORT_OS_ENOATTR)
		return 0;
	if (error != 0)
		return error;
	d = kmalloc(len + 1, GFP_KERNEL);
	if (d == NULL)
		return ENOMEM;
	error = xport_getxattr(ip, name, d, &len);
	if (error == 0)
		error = acl_decode(d, len, a, max, countp);
	kfree(d);
	return error;
}

/*
 * XFS leaves the list alone when the mode changes; the caller sees to both.
 * With no entries the list goes, if there is one.
 */
int
nb_inode_set_acl(struct inode *ip, bool dflt, const struct nb_ace *a,
    unsigned int count)
{
	const size_t len = sizeof(struct disk_acl) +
	    count * sizeof(struct disk_ace);
	struct disk_acl *d;
	unsigned int i;
	int error;

	if (count == 0) {
		error = xport_setxattr(ip, acl_name(dflt), NULL, 0, 0);
		return error == XPORT_OS_ENOATTR ? 0 : error;
	}
	d = kzalloc(len, GFP_KERNEL);
	if (d == NULL)
		return ENOMEM;
	d->count = cpu_to_be32(count);
	for (i = 0; i < count; i++) {
		d->ace[i].tag = cpu_to_be32(a[i].tag);
		d->ace[i].id = cpu_to_be32(a[i].id);
		d->ace[i].perm = cpu_to_be16(a[i].perm);
	}
	error = xport_setxattr(ip, acl_name(dflt), d, len, 0);
	kfree(d);
	return error;
}

/*
 * Changes
 */
int
nb_inode_create(struct inode *dir, const char *name, size_t len,
    uint32_t mode, uint32_t rmajor, uint32_t rminor, struct inode **ipp)
{
	const dev_t rdev = MKDEV(rmajor, rminor);

	if (MAJOR(rdev) != rmajor || MINOR(rdev) != rminor)
		return EINVAL;
	return xport_create(dir, name, len, mode, rdev, ipp);
}

int
nb_inode_rename(struct inode *sdir, const char *sname, size_t slen,
    struct inode *tdir, const char *tname, size_t tlen)
{
	return xport_rename(sdir, sname, slen, tdir, tname, tlen, 0);
}

static struct timespec64
time_in(struct nb_time t)
{
	return (struct timespec64){ .tv_sec = t.sec, .tv_nsec = t.nsec };
}

int
nb_inode_setattr(struct inode *ip, unsigned int what, const struct nb_attr *a)
{
	struct iattr ia;

	memset(&ia, 0, sizeof(ia));
	if (what & NB_SET_MODE) {
		ia.ia_valid |= ATTR_MODE;
		ia.ia_mode = (ip->i_mode & S_IFMT) | (a->mode & ~S_IFMT);
	}
	if (what & NB_SET_UID) {
		ia.ia_valid |= ATTR_UID;
		ia.ia_vfsuid.val = a->uid;
	}
	if (what & NB_SET_GID) {
		ia.ia_valid |= ATTR_GID;
		ia.ia_vfsgid.val = a->gid;
	}
	if (what & NB_SET_SIZE) {
		ia.ia_valid |= ATTR_SIZE;
		ia.ia_size = a->size;
	}
	if (what & NB_SET_ATIME) {
		ia.ia_valid |= ATTR_ATIME | ATTR_ATIME_SET;
		ia.ia_atime = time_in(a->atime);
	}
	if (what & NB_SET_MTIME) {
		ia.ia_valid |= ATTR_MTIME | ATTR_MTIME_SET;
		ia.ia_mtime = time_in(a->mtime);
	}
	return xport_setattr(ip, &ia);
}

/*
 * Data
 */
int
nb_inode_write(struct inode *ip, struct os_uio *uio, int64_t *pos, size_t len,
    bool append, bool dsync, bool sync, size_t *done)
{
/* Those of NB_FLAGS that are not among flags are cleared. */
int
nb_inode_setflags(struct inode *ip, unsigned int flags)
{
	const u32 all = FS_XFLAG_IMMUTABLE | FS_XFLAG_APPEND | FS_XFLAG_NODUMP;
	const u32 set =
	    ((flags & NB_FLAG_IMMUTABLE) ? FS_XFLAG_IMMUTABLE : 0) |
	    ((flags & NB_FLAG_APPEND) ? FS_XFLAG_APPEND : 0) |
	    ((flags & NB_FLAG_NODUMP) ? FS_XFLAG_NODUMP : 0);

	return xport_setflags(ip, set, all & ~set);
}

	const int flags = (append ? XPORT_IO_APPEND : 0) |
	    (dsync ? XPORT_IO_DSYNC : 0) | (sync ? XPORT_IO_SYNC : 0);
	loff_t off = *pos;
	int error;

	error = xport_write(ip, uio, &off, len, flags, done);
	*pos = off;
	return error;
}

int
nb_inode_allocate(struct inode *ip, int64_t pos, int64_t len)
{
	return xport_fallocate(ip, FALLOC_FL_ALLOCATE_RANGE, pos, len);
}

int
nb_inode_punch(struct inode *ip, int64_t pos, int64_t len)
{
	return xport_fallocate(ip,
	    FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, pos, len);
}

static_assert(sizeof(struct xport_wb) <= sizeof(((struct nb_wb *)0)->port));

static void
wb_done(struct xport_wb *wb, int error)
{
	struct nb_wb *w = wb->arg;

	(*w->done)(w, error);
}

static struct xport_wb *
wb_init(struct nb_wb *w)
{
	struct xport_wb *wb = (struct xport_wb *)w->port;

	memset(wb, 0, sizeof(*wb));
	wb->pos = w->pos;
	wb->len = w->len;
	wb->data = w->data;
	wb->done = wb_done;
	wb->arg = w;
	return wb;
}

int
nb_inode_writeback(struct inode *ip, struct nb_wb *w)
{
	struct xport_wb *wb = wb_init(w);

	return xport_writeback(ip, &wb, 1);
}

int
nb_inode_writeback_nowait(struct inode *ip, struct nb_wb *w)
{
	return xport_writeback_nowait(ip, wb_init(w));
}

/* What xport_readlink() gave. */
void
nb_inode_free(char *p)
{
	kfree(p);
}
