/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Mounts, for reading only, and how a vnode comes about.  See NOTES.md.
 */

#include <sys/cdefs.h>

#include "nb_node.h"
#include "xfs_args.h"

#include <sys/bitops.h>
#include <sys/conf.h>
#include <sys/fcntl.h>
#include <sys/fstypes.h>
#include <sys/kauth.h>
#include <sys/kmem.h>
#include <sys/namei.h>
#include <sys/pool.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#include <miscfs/specfs/specdev.h>

#include <uvm/uvm_extern.h>

#define NB_OPTIONS_MAX	1024
#define NB_NAME_MAX	255

/* What a file server gives to its clients. */
struct nb_fid {
	uint16_t	 len;
	uint16_t	 reserved;
	uint32_t	 gen;
	uint64_t	 ino;
};
CTASSERT(offsetof(struct nb_fid, len) == offsetof(struct fid, fid_len));

static struct pool nb_node_pool;

static const struct genfs_ops nb_genfsops = {
	.gop_size	= genfs_size
};

/*
 * Mount
 */

/* Gives the device open, or an error. */
static int
nb_open_device(struct mount *mp, const char *fspec, struct os_bdev **bp)
{
	struct vnode *vp;
	int error;

	error = namei_simple_user(fspec, NSM_FOLLOW_NOEMULROOT, &vp);
	if (error)
		return error;
	if (vp->v_type != VBLK || bdevsw_lookup(vp->v_rdev) == NULL) {
		error = vp->v_type != VBLK ? ENOTBLK : ENXIO;
		vrele(vp);
		return error;
	}

	vn_lock(vp, LK_EXCLUSIVE | LK_RETRY);
	error = kauth_authorize_system(curlwp->l_cred, KAUTH_SYSTEM_MOUNT,
	    KAUTH_REQ_SYSTEM_MOUNT_DEVICE, mp, vp, KAUTH_ARG(VREAD));
	VOP_UNLOCK(vp);
	if (error) {
		vrele(vp);
		return error;
	}
	return nb_bdev_open(vp, true, bp);
}

static void
nb_mount_setup(struct mount *mp, struct os_mount *m)
{
	const dev_t dev = nb_bdev_vnode(m->bdev)->v_rdev;
	struct statvfs *st = &mp->mnt_stat;

	st->f_fsidx.__fsid_val[0] = (int32_t)dev;
	st->f_fsidx.__fsid_val[1] = makefstype(MOUNT_XFS);
	st->f_fsid = st->f_fsidx.__fsid_val[0];
	st->f_namemax = NB_NAME_MAX;
	mp->mnt_flag |= MNT_LOCAL;
	mp->mnt_iflag |= IMNT_MPSAFE | IMNT_SHRLOOKUP;
	mp->mnt_dev_bshift = DEV_BSHIFT;
	mp->mnt_data = m;
}

static int
nb_mountfs(struct mount *mp, struct os_bdev *bdev, const char *options)
{
	struct os_mount *m;
	struct nb_space space;
	int error;

	m = kmem_zalloc(sizeof(*m), KM_SLEEP);
	m->bdev = bdev;
	error = nb_super_mount(bdev, m, options, nb_bdev_vnode(bdev)->v_rdev,
	    &m->sb);
	if (error)
		goto fail;
	error = nb_super_space(m->sb, &space);
	if (error == 0 && !powerof2(space.bsize))
		error = EINVAL;
	if (error) {
		xport_unmount(m->sb);
		goto fail;
	}
	nb_mount_setup(mp, m);
	mp->mnt_fs_bshift = ffs32(space.bsize) - 1;
	spec_node_setmountedfs(nb_bdev_vnode(bdev), mp);
	return 0;

fail:
	kmem_free(m, sizeof(*m));
	return error;
}

static int
nb_mount_new(struct mount *mp, const char *path, const struct xfs_args *args)
{
	struct os_bdev *bdev;
	char *options = NULL;
	int error;

	if (args->options != NULL) {
		options = kmem_alloc(NB_OPTIONS_MAX, KM_SLEEP);
		error = copyinstr(args->options, options, NB_OPTIONS_MAX, NULL);
		if (error)
			goto out;
	}
	/* Nobody would undo the mount if this failed after it. */
	error = set_statvfs_info(path, UIO_USERSPACE, args->fspec,
	    UIO_USERSPACE, mp->mnt_op->vfs_name, mp, curlwp);
	if (error)
		goto out;
	error = nb_open_device(mp, args->fspec, &bdev);
	if (error)
		goto out;
	error = nb_mountfs(mp, bdev, options);
	if (error)
		os_bdev_close(bdev);
out:
	if (options != NULL)
		kmem_free(options, NB_OPTIONS_MAX);
	return error;
}

static int
nb_vfs_mount(struct mount *mp, const char *path, void *data, size_t *len)
{
	struct xfs_args *args = data;

	if (args == NULL || *len < sizeof(*args))
		return EINVAL;
	if (mp->mnt_flag & MNT_GETARGS) {
		memset(args, 0, sizeof(*args));
		*len = sizeof(*args);
		return 0;
	}
	if ((mp->mnt_flag & MNT_RDONLY) == 0)
		return EROFS;
	if (mp->mnt_flag & MNT_UPDATE)
		return args->fspec == NULL ? 0 : EOPNOTSUPP;
	return nb_mount_new(mp, path, args);
}

static int
nb_vfs_start(struct mount *mp, int flags)
{

	return 0;
}

static int
nb_vfs_unmount(struct mount *mp, int mntflags)
{
	struct os_mount *m = VFSTONB(mp);
	int error;

	error = vflush(mp, NULLVP, (mntflags & MNT_FORCE) ? FORCECLOSE : 0);
	if (error)
		return error;
	xport_unmount(m->sb);
	spec_node_setmountedfs(nb_bdev_vnode(m->bdev), NULL);
	os_bdev_close(m->bdev);
	kmem_free(m, sizeof(*m));
	mp->mnt_data = NULL;
	mp->mnt_flag &= ~MNT_LOCAL;
	return 0;
}

static int
nb_vfs_statvfs(struct mount *mp, struct statvfs *st)
{
	struct nb_space space;
	int error;

	error = nb_super_space(VFSTONB(mp)->sb, &space);
	if (error)
		return error;
	st->f_bsize = st->f_frsize = space.bsize;
	st->f_iosize = MAX(space.bsize, PAGE_SIZE);
	st->f_blocks = space.blocks;
	st->f_bfree = space.bfree;
	st->f_bavail = space.bavail;
	st->f_bresvd = space.bfree - MIN(space.bavail, space.bfree);
	st->f_files = space.files;
	st->f_ffree = st->f_favail = space.ffree;
	st->f_fresvd = 0;
	copy_statvfs_info(st, mp);
	return 0;
}

static int
nb_vfs_sync(struct mount *mp, int waitfor, kauth_cred_t cred)
{

	return 0;
}

/*
 * Vnodes
 */

static int
nb_vfs_vget(struct mount *mp, ino_t ino, int lktype, struct vnode **vpp)
{
	const uint64_t key = ino;
	int error;

	error = vcache_get(mp, &key, sizeof(key), vpp);
	if (error == 0) {
		error = vn_lock(*vpp, lktype);
		if (error)
			vrele(*vpp);
	}
	if (error)
		*vpp = NULL;
	return error;
}

static int
nb_vfs_root(struct mount *mp, int lktype, struct vnode **vpp)
{

	return nb_vfs_vget(mp, nb_super_rootino(VFSTONB(mp)->sb), lktype, vpp);
}

struct nb_node *
nb_node_alloc(struct inode *ip)
{
	struct nb_node *n = pool_get(&nb_node_pool, PR_WAITOK);

	memset(n, 0, sizeof(*n));
	n->ip = ip;
	n->ino = nb_inode_ino(ip);
	mutex_init(&n->acllock, MUTEX_DEFAULT, IPL_NONE);
	return n;
}

void
nb_node_free(struct nb_node *n)
{

	if (n->acl != NULL)
		acl_free(n->acl);
	mutex_destroy(&n->acllock);
	pool_put(&nb_node_pool, n);
}

/*
 * A file may be longer than what genfs can round up to pages and blocks
 * without an overflow.  What is past that cannot be read.
 */
static voff_t
nb_file_vsize(struct mount *mp, uint64_t size)
{
	const uint64_t unit = MAX((uint64_t)1 << mp->mnt_fs_bshift, PAGE_SIZE);

	return MIN(size, (uint64_t)INT64_MAX + 1 - 2 * unit);
}

static void
nb_vnode_init(struct vnode *vp, struct mount *mp, struct nb_node *n)
{
	struct nb_attr a;

	nb_inode_attr(n->ip, &a);
	vp->v_tag = VT_NON;	/* there is no number for XFS */
	vp->v_type = IFTOVT(a.mode);
	vp->v_op = nb_vnodeop_p;
	vp->v_data = n;
	genfs_node_init(vp, &nb_genfsops);

	if (vp->v_type == VBLK || vp->v_type == VCHR) {
		vp->v_op = nb_specop_p;
		spec_node_init(vp, makedev(a.rmajor, a.rminor));
	} else if (vp->v_type == VFIFO)
		vp->v_op = nb_fifoop_p;
	if (n->ino == nb_super_rootino(VFSTONB(mp)->sb))
		vp->v_vflag |= VV_ROOT;
	uvm_vnp_setsize(vp,
	    vp->v_type == VREG ? nb_file_vsize(mp, a.size) : 0);
}

/*
 * XFS has its own cache of inodes, and whoever wants the vnode may have got
 * the inode from there.  See section 2 of NOTES.md.
 */
static int
nb_vfs_loadvnode(struct mount *mp, struct vnode *vp, const void *key,
    size_t len, const void **newkey)
{
	struct nb_node *n;
	struct inode *ip;
	uint64_t ino;
	int error;

	KASSERT(len == sizeof(ino));
	memcpy(&ino, key, sizeof(ino));
	error = xport_iget(VFSTONB(mp)->sb, ino, &ip);
	if (error)
		return error;
	error = xport_inode_attach(ip, (struct os_vnode *)vp);
	if (error) {
		nb_inode_rele(ip);
		return error;
	}
	n = nb_node_alloc(ip);
	nb_vnode_init(vp, mp, n);
	*newkey = &n->ino;
	return 0;
}

static int
nb_vfs_fhtovp(struct mount *mp, struct fid *fid, int lktype,
    struct vnode **vpp)
{
	struct nb_attr a;
	struct nb_fid f;
	int error;

	*vpp = NULL;
	if (fid->fid_len != sizeof(f))
		return EINVAL;
	memcpy(&f, fid, sizeof(f));
	error = nb_vfs_vget(mp, f.ino, lktype, vpp);
	if (error)
		return error;
	nb_inode_attr(VTONB(*vpp)->ip, &a);
	if (a.gen != f.gen || a.mode == 0) {
		vput(*vpp);
		*vpp = NULL;
		return ESTALE;
	}
	return 0;
}

static int
nb_vfs_vptofh(struct vnode *vp, struct fid *fid, size_t *len)
{
	const size_t space = *len;
	struct nb_attr a;
	struct nb_fid f;

	*len = sizeof(f);
	if (space < sizeof(f))
		return E2BIG;
	nb_inode_attr(VTONB(vp)->ip, &a);
	memset(&f, 0, sizeof(f));
	f.len = sizeof(f);
	f.gen = a.gen;
	f.ino = a.ino;
	memcpy(fid, &f, sizeof(f));
	return 0;
}

static void
nb_vfs_init(void)
{

	pool_init(&nb_node_pool, sizeof(struct nb_node), 0, 0, 0, "xfsnode",
	    &pool_allocator_nointr, IPL_NONE);
}

static void
nb_vfs_done(void)
{

	pool_destroy(&nb_node_pool);
}

static const struct vnodeopv_desc * const nb_opv_descs[] = {
	&nb_vnodeop_opv_desc,
	&nb_specop_opv_desc,
	&nb_fifoop_opv_desc,
	NULL
};

struct vfsops nb_vfsops = {
	.vfs_name		= MOUNT_XFS,
	.vfs_min_mount_data	= sizeof(struct xfs_args),
	.vfs_mount		= nb_vfs_mount,
	.vfs_start		= nb_vfs_start,
	.vfs_unmount		= nb_vfs_unmount,
	.vfs_root		= nb_vfs_root,
	.vfs_quotactl		= (void *)eopnotsupp,
	.vfs_statvfs		= nb_vfs_statvfs,
	.vfs_sync		= nb_vfs_sync,
	.vfs_vget		= nb_vfs_vget,
	.vfs_loadvnode		= nb_vfs_loadvnode,
	.vfs_fhtovp		= nb_vfs_fhtovp,
	.vfs_vptofh		= nb_vfs_vptofh,
	.vfs_init		= nb_vfs_init,
	.vfs_done		= nb_vfs_done,
	.vfs_snapshot		= (void *)eopnotsupp,
	.vfs_extattrctl		= vfs_stdextattrctl,
	.vfs_suspendctl		= genfs_suspendctl,
	.vfs_renamelock_enter	= genfs_renamelock_enter,
	.vfs_renamelock_exit	= genfs_renamelock_exit,
	.vfs_fsync		= (void *)eopnotsupp,
	.vfs_opv_descs		= nb_opv_descs
};
