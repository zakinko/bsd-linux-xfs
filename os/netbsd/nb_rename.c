/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Rename.  genfs_rename.c finds the order in which to lock the vnodes and does
 * everything around it; it asks us what follows.
 */

#include <sys/cdefs.h>

#include "nb_node.h"

#include <sys/namei.h>
#include <sys/stat.h>

static struct nb_attr
nb_attr_of(struct vnode *vp)
{
	struct nb_attr a;

	memset(&a, 0, sizeof(a));
	if (vp != NULL)
		nb_inode_attr(VTONB(vp)->ip, &a);
	return a;
}

/* XFS looks at this by itself before it takes the directory away. */
static bool
nb_gro_directory_empty_p(struct mount *mp, kauth_cred_t cred,
    struct vnode *vp, struct vnode *dvp)
{

	return true;
}

/* And at the flags of the files. */
static int
nb_gro_rename_check_possible(struct mount *mp, struct vnode *fdvp,
    struct vnode *fvp, struct vnode *tdvp, struct vnode *tvp)
{

	return 0;
}

static int
nb_gro_remove_check_possible(struct mount *mp, struct vnode *dvp,
    struct vnode *vp)
{

	return 0;
}

static int
nb_gro_rename_check_permitted(struct mount *mp, kauth_cred_t cred,
    struct vnode *fdvp, struct vnode *fvp, struct vnode *tdvp,
    struct vnode *tvp)
{
	const struct nb_attr fd = nb_attr_of(fdvp), f = nb_attr_of(fvp);
	const struct nb_attr td = nb_attr_of(tdvp), t = nb_attr_of(tvp);

	return genfs_ufslike_rename_check_permitted(cred,
	    fdvp, fd.mode & ALLPERMS, fd.uid, fvp, f.uid,
	    tdvp, td.mode & ALLPERMS, td.uid, tvp, t.uid);
}

static int
nb_gro_remove_check_permitted(struct mount *mp, kauth_cred_t cred,
    struct vnode *dvp, struct vnode *vp)
{
	const struct nb_attr d = nb_attr_of(dvp), a = nb_attr_of(vp);

	return genfs_ufslike_remove_check_permitted(cred, dvp,
	    d.mode & ALLPERMS, d.uid, vp, a.uid);
}

static int
nb_gro_rename(struct mount *mp, kauth_cred_t cred, struct vnode *fdvp,
    struct componentname *fcnp, void *fde, struct vnode *fvp,
    struct vnode *tdvp, struct componentname *tcnp, void *tde,
    struct vnode *tvp, nlink_t *tvp_nlinkp)
{
	int error;

	error = nb_inode_rename(VTONB(fdvp)->ip, fcnp->cn_nameptr,
	    fcnp->cn_namelen, VTONB(tdvp)->ip, tcnp->cn_nameptr,
	    tcnp->cn_namelen);
	if (error)
		return error;
	if (tvp != NULL)
		*tvp_nlinkp = nb_attr_of(tvp).nlink;
	genfs_rename_cache_purge(fdvp, fvp, tdvp, tvp);
	return 0;
}

/* Both names are of the same file, so all there is to do is to drop one. */
static int
nb_gro_remove(struct mount *mp, kauth_cred_t cred, struct vnode *dvp,
    struct componentname *cnp, void *de, struct vnode *vp,
    nlink_t *tvp_nlinkp)
{
	int error;

	error = xport_remove(VTONB(dvp)->ip, cnp->cn_nameptr, cnp->cn_namelen,
	    false);
	if (error)
		return error;
	cache_purge(vp);
	*tvp_nlinkp = nb_attr_of(vp).nlink;
	return 0;
}

static int
nb_gro_lookup(struct mount *mp, struct vnode *dvp, struct componentname *cnp,
    void *de, struct vnode **vpp)
{

	return nb_find(dvp, cnp->cn_nameptr, cnp->cn_namelen, vpp);
}

static int
nb_gro_lock_directory(struct mount *mp, struct vnode *vp)
{

	vn_lock(vp, LK_EXCLUSIVE | LK_RETRY);
	/* Forced away, or removed. */
	if (vp->v_mount != mp || nb_attr_of(vp).nlink == 0) {
		VOP_UNLOCK(vp);
		return ENOENT;
	}
	return 0;
}

/*
 * Is fdvp above tdvp?  Then *vpp is the directory on the way that is right
 * below it, and otherwise NULL.  No directory can move meanwhile, as this
 * needs the rename lock of the mount.
 */
static int
nb_gro_genealogy(struct mount *mp, kauth_cred_t cred, struct vnode *fdvp,
    struct vnode *tdvp, struct vnode **vpp)
{
	struct vnode *vp = tdvp, *dvp;
	int error;

	*vpp = NULL;
	vref(vp);
	for (;;) {
		error = nb_gro_lock_directory(mp, vp);
		if (error) {
			vrele(vp);
			return error;
		}
		if ((vp->v_vflag & VV_ROOT) != 0) {
			vput(vp);
			return 0;
		}
		error = nb_find(vp, "..", 2, &dvp);
		VOP_UNLOCK(vp);
		if (error) {
			vrele(vp);
			return error;
		}
		if (dvp == fdvp) {
			vrele(dvp);
			*vpp = vp;
			return 0;
		}
		vrele(vp);
		vp = dvp;
	}
}

static const struct genfs_rename_ops nb_rename_ops = {
	.gro_directory_empty_p		= nb_gro_directory_empty_p,
	.gro_rename_check_possible	= nb_gro_rename_check_possible,
	.gro_rename_check_permitted	= nb_gro_rename_check_permitted,
	.gro_remove_check_possible	= nb_gro_remove_check_possible,
	.gro_remove_check_permitted	= nb_gro_remove_check_permitted,
	.gro_rename			= nb_gro_rename,
	.gro_remove			= nb_gro_remove,
	.gro_lookup			= nb_gro_lookup,
	.gro_genealogy			= nb_gro_genealogy,
	.gro_lock_directory		= nb_gro_lock_directory
};

static int
nb_sane_rename(struct vnode *fdvp, struct componentname *fcnp,
    struct vnode *tdvp, struct componentname *tcnp, kauth_cred_t cred,
    bool posixly_correct)
{
	int fde, tde;		/* genfs only hands them on */

	/* genfs would take these for two links to the file and remove one. */
	if (fdvp == tdvp && VFSTONB(fdvp->v_mount)->nocase &&
	    fcnp->cn_namelen == tcnp->cn_namelen &&
	    strncasecmp(fcnp->cn_nameptr, tcnp->cn_nameptr,
	    fcnp->cn_namelen) == 0)
		return 0;
	return genfs_sane_rename(&nb_rename_ops, fdvp, fcnp, &fde, tdvp, tcnp,
	    &tde, cred, posixly_correct);
}

int
nb_vop_rename(void *v)
{

	return genfs_insane_rename(v, nb_sane_rename);
}
