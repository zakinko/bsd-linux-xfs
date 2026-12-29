/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Mounts, and how a vnode comes about.  See NOTES.md.
 */

#include <sys/cdefs.h>

#include "nb_node.h"
#include "xfs_args.h"

#include <sys/bitops.h>
#include <sys/conf.h>
#include <sys/fcntl.h>
#include <sys/fstrans.h>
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

/*
 * Mount
 */
static void
nb_free_options(char *options)
{

	kmem_free(options, NB_OPTIONS_MAX);
}

static int
nb_device_check(struct mount *mp, struct vnode *vp, accmode_t accmode)
{
	int error;

	vn_lock(vp, LK_EXCLUSIVE | LK_RETRY);
	error = kauth_authorize_system(curlwp->l_cred, KAUTH_SYSTEM_MOUNT,
	    KAUTH_REQ_SYSTEM_MOUNT_DEVICE, mp, vp, KAUTH_ARG(accmode));
	VOP_UNLOCK(vp);
	return error;
}

static int
nb_device_open(struct mount *mp, struct vnode *vp, bool readonly,
    struct os_bdev **bp)
{
	int error;

	error = nb_device_check(mp, vp, readonly ? VREAD : VREAD | VWRITE);
	if (error)
		return error;
	vref(vp);		/* nb_bdev_open() takes one in any case */
	return nb_bdev_open(vp, readonly, bp);
}

/*
 * Gives the device open, or an error.  The log may have to be recovered, so
 * mounting for reading only also writes if it can.
 */
static int
nb_open_device(struct mount *mp, const char *fspec, struct os_bdev **bp)
{
	struct vnode *vp;
	int error;

	error = namei_simple_user(fspec, NSM_FOLLOW_NOEMULROOT, &vp);
	if (error)
		return error;
	if (vp->v_type != VBLK || bdevsw_lookup(vp->v_rdev) == NULL)
		error = vp->v_type != VBLK ? ENOTBLK : ENXIO;
	if (error == 0) {
		error = nb_device_open(mp, vp, false, bp);
		if (error != 0 && error != EBUSY &&
		    (mp->mnt_flag & MNT_RDONLY) != 0)
			error = nb_device_open(mp, vp, true, bp);
	}
	vrele(vp);
	return error;
}

/*
 * XFS has lists of permissions without being asked, so say so.  An update
 * leaves only the flags that it was given.
 */
static void
nb_mount_flags(struct mount *mp)
{

	mp->mnt_flag |= MNT_LOCAL | MNT_POSIX1EACLS;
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
	nb_mount_flags(mp);
	mp->mnt_iflag |= IMNT_MPSAFE | IMNT_SHRLOOKUP | IMNT_CAN_RWTORO;
	mp->mnt_dev_bshift = DEV_BSHIFT;
	mp->mnt_data = m;
}

/* A block has to be written in one go. */
static int
nb_mount_check(struct os_mount *m, bool readonly)
{
	struct nb_space space;
	int error;

	error = nb_super_space(m->sb, &space);
	if (error)
		return error;
	if (!powerof2(space.bsize))
		return EINVAL;
	if (!readonly && space.bsize > MAXPHYS) {
		printf("%s: blocks of %u bytes are too large to write\n",
		    m->mp->mnt_stat.f_mntonname, space.bsize);
		return EROFS;
	}
	m->mp->mnt_fs_bshift = ffs32(space.bsize) - 1;
	return 0;
}

static int
nb_mountfs(struct mount *mp, struct os_bdev *bdev, const char *options)
{
	const bool readonly = (mp->mnt_flag & MNT_RDONLY) != 0;
	struct os_mount *m;
	int error;

	m = kmem_zalloc(sizeof(*m), KM_SLEEP);
	m->mp = mp;
	m->bdev = bdev;
	error = nb_writer_start(m);
	if (error)
		goto fail;
	error = nb_super_mount(bdev, m, options, nb_bdev_vnode(bdev)->v_rdev,
	    readonly, (mp->mnt_flag & MNT_NOATIME) != 0, &m->sb);
	if (error)
		goto fail_writer;
	error = nb_mount_check(m, readonly);
	if (error)
		goto fail_mount;
	m->nocase = xport_nocase(m->sb);
	nb_mount_setup(mp, m);
	spec_node_setmountedfs(nb_bdev_vnode(bdev), mp);
	return 0;

fail_mount:
	xport_unmount(m->sb);
fail_writer:
	nb_writer_stop(m);
fail:
	kmem_free(m, sizeof(*m));
	return error;
}

/*
 * Gives a copy of the options.  A new file belongs to the group of its
 * directory, as on all file systems here, unless the user says "nogrpid".
 */
static int
nb_copy_options(const struct xfs_args *args, char **optionsp)
{
	static const char first[] = "grpid,";
	const size_t len = sizeof(first) - 1;
	char *options;
	int error = 0;

	options = kmem_zalloc(NB_OPTIONS_MAX, KM_SLEEP);
	memcpy(options, first, len);
	if (args->options != NULL)
		error = copyinstr(args->options, options + len,
		    NB_OPTIONS_MAX - len, NULL);
	if (error)
		nb_free_options(options);
	else
		*optionsp = options;
	return error;
}

static int
nb_mount_new(struct mount *mp, const char *path, const struct xfs_args *args)
{
	struct os_bdev *bdev;
	char *options;
	int error;

	error = nb_copy_options(args, &options);
	if (error)
		return error;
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
	nb_free_options(options);
	return error;
}

static int
nb_remount(struct mount *mp, const char *options)
{
	struct os_mount *m = VFSTONB(mp);
	const bool towrite = (mp->mnt_iflag & IMNT_WANTRDWR) != 0;
	const bool toread = (mp->mnt_iflag & IMNT_WANTRDONLY) != 0;
	bool readonly = (mp->mnt_flag & MNT_RDONLY) != 0;
	int error = 0;

	if (towrite) {
		readonly = false;
		error = nb_device_check(mp, nb_bdev_vnode(m->bdev),
		    VREAD | VWRITE);
		if (error == 0 && os_bdev_readonly(m->bdev))
			error = EROFS;
		if (error == 0)
			error = nb_mount_check(m, false);
	} else if (toread) {
		readonly = true;
		/* Files that are open for writing, or mapped so, are busy. */
		error = vflush(mp, NULLVP, WRITECLOSE |
		    ((mp->mnt_flag & MNT_FORCE) != 0 ? FORCECLOSE : 0));
	}
	if (error)
		return error;
	return xport_remount(m->sb, options, readonly);
}

static int
nb_mount_update(struct mount *mp, const struct xfs_args *args)
{
	char *options;
	int error;

	error = nb_copy_options(args, &options);
	if (error)
		return error;
	error = nb_remount(mp, options);
	if (error == 0)
		nb_mount_flags(mp);
	nb_free_options(options);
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
	if (mp->mnt_flag & MNT_UPDATE)
		return nb_mount_update(mp, args);
	return nb_mount_new(mp, path, args);
}

static int
nb_vfs_start(struct mount *mp, int flags)
{

	return 0;
}

/* Afterwards the file system may be gone. */
static int
nb_vfs_suspendctl(struct mount *mp, int cmd)
{
	struct os_mount *m = VFSTONB(mp);
	int error;

	if (cmd == SUSPEND_SUSPEND)
		nb_writer_pause(m, true);
	error = genfs_suspendctl(mp, cmd);
	if (m != NULL && (cmd == SUSPEND_RESUME || error != 0))
		nb_writer_pause(m, false);
	return error;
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
	nb_writer_stop(m);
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

	/*
	 * fss(4) suspends the file system, has it written, and wants to be told
	 * of every write from then on, by fscow_run().  os_block.c does not do
	 * that, and the log would have to be empty as well.  Nobody else who
	 * has it suspended comes here but the unmount.
	 */
	if (fstrans_is_owner(mp) && (mp->mnt_iflag & IMNT_UNMOUNT) == 0)
		return EOPNOTSUPP;
	/* The files have the syncer, and XFS has its own for the log. */
	if (waitfor == MNT_LAZY || (mp->mnt_flag & MNT_RDONLY) != 0)
		return 0;
	return xport_sync(VFSTONB(mp)->sb);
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
nb_node_alloc(struct vnode *vp, struct inode *ip)
{
	struct nb_node *n = pool_get(&nb_node_pool, PR_WAITOK);

	memset(n, 0, sizeof(*n));
	n->vp = vp;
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
 * without an overflow.  What is past that cannot be read
 * or written.
 */
voff_t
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
	n = nb_node_alloc(vp, ip);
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

	nb_pages_init();
	pool_init(&nb_node_pool, sizeof(struct nb_node), 0, 0, 0, "xfsnode",
	    &pool_allocator_nointr, IPL_NONE);
}

static void
nb_vfs_done(void)
{

	pool_destroy(&nb_node_pool);
	nb_pages_fini();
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
	.vfs_suspendctl		= nb_vfs_suspendctl,
	.vfs_renamelock_enter	= genfs_renamelock_enter,
	.vfs_renamelock_exit	= genfs_renamelock_exit,
	.vfs_fsync		= (void *)eopnotsupp,
	.vfs_opv_descs		= nb_opv_descs
};
