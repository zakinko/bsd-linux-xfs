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
    const char *options, uint64_t dev, struct super_block **sbp)
{
	const struct xport_mount_args args = {
		.bdev		= bdev,
		.mnt		= mnt,
		.options	= options,
		.dev		= dev,
		.readonly	= true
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

/* Those that do not change as long as the inode is in use. */
void
nb_inode_attr(struct inode *ip, struct nb_attr *a)
{
	memset(a, 0, sizeof(*a));
	a->ino = ip->i_ino;
	a->size = i_size_read(ip);
	a->mode = ip->i_mode;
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
#define NB_ACL_NAME	"trusted.SGI_ACL_FILE"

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

/* A file without a list has zero entries. */
int
nb_inode_acl(struct inode *ip, struct nb_ace *a, unsigned int max,
    unsigned int *countp)
{
	struct disk_acl *d;
	size_t len = 0;
	int error;

	*countp = 0;
	error = xport_getxattr(ip, NB_ACL_NAME, NULL, &len);
	if (error == XPORT_OS_ENOATTR)
		return 0;
	if (error != 0)
		return error;
	d = kmalloc(len + 1, GFP_KERNEL);
	if (d == NULL)
		return ENOMEM;
	error = xport_getxattr(ip, NB_ACL_NAME, d, &len);
	if (error == 0)
		error = acl_decode(d, len, a, max, countp);
	kfree(d);
	return error;
}

/* What xport_readlink() gave. */
void
nb_inode_free(char *p)
{
	kfree(p);
}
