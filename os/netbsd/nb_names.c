/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Vnode operations on names.  XFS itself checks, with its own locks held, that
 * a name is there or free, that a directory is empty, and the immutable and
 * append only flags.
 */

#include <sys/cdefs.h>

#include "nb_node.h"

#include <sys/namei.h>
#include <sys/stat.h>

/*
 * Looking up
 */

/* The vnode of an inode, of which the reference is given up. */
static int
nb_vnode_of(struct mount *mp, struct inode *ip, struct vnode **vpp)
{
	/* While we have this one the number does not get another meaning. */
	const uint64_t ino = nb_inode_ino(ip);
	int error;

	error = vcache_get(mp, &ino, sizeof(ino), vpp);
	nb_inode_rele(ip);
	return error;
}

/* Any name but ".". */
int
nb_find(struct vnode *dvp, const char *name, size_t len, struct vnode **vpp)
{
	struct inode *ip;
	int error;

	error = xport_lookup(VTONB(dvp)->ip, name, len, &ip);
	if (error)
		return error;
	return nb_vnode_of(dvp->v_mount, ip, vpp);
}

/*
 * The cache tells upper from lower case.  Where XFS does not, it cannot know
 * that a name is not there any more once another one has been created.
 */
static int
nb_find_cached(struct vnode *dvp, struct componentname *cnp,
    struct vnode **vpp)
{
	int error;

	if (cache_lookup(dvp, cnp->cn_nameptr, cnp->cn_namelen,
	    cnp->cn_nameiop, cnp->cn_flags, NULL, vpp))
		return *vpp == NULL ? ENOENT : 0;
	error = nb_find(dvp, cnp->cn_nameptr, cnp->cn_namelen, vpp);
	if (cnp->cn_nameiop == LOOKUP && (error == 0 ||
	    (error == ENOENT && !VFSTONB(dvp->v_mount)->nocase)))
		cache_enter(dvp, *vpp, cnp->cn_nameptr, cnp->cn_namelen,
		    cnp->cn_flags);
	return error;
}

/* The name is going to be taken away from the file it belongs to. */
static int
nb_may_delete(struct vnode *dvp, struct vnode *vp, kauth_cred_t cred)
{
	struct nb_attr da, a;
	int error;

	error = VOP_ACCESS(dvp, VWRITE, cred);
	if (error)
		return error;
	nb_inode_attr(VTONB(dvp)->ip, &da);
	if ((da.mode & S_ISTXT) == 0)
		return 0;
	nb_inode_attr(VTONB(vp)->ip, &a);
	error = kauth_authorize_vnode(cred, KAUTH_VNODE_DELETE, vp, dvp,
	    genfs_can_sticky(dvp, cred, da.uid, a.uid));
	return error != 0 ? EPERM : 0;
}

/* What the caller wants to do with the last name of a path. */
static int
nb_lookup_last(struct vnode *dvp, struct componentname *cnp, int found,
    struct vnode *vp)
{
	int error;

	if (found == ENOENT &&
	    (cnp->cn_nameiop == CREATE || cnp->cn_nameiop == RENAME)) {
		if (nb_rdonly(dvp))
			return EROFS;
		error = VOP_ACCESS(dvp, VWRITE, cnp->cn_cred);
		return error != 0 ? error : EJUSTRETURN;
	}
	if (found != 0 ||
	    (cnp->cn_nameiop != DELETE && cnp->cn_nameiop != RENAME))
		return found;
	if (vp == dvp)
		return cnp->cn_nameiop == RENAME ? EISDIR : 0;
	return nb_may_delete(dvp, vp, cnp->cn_cred);
}

int
nb_vop_lookup(void *v)
{
	struct vop_lookup_v2_args *ap = v;
	struct vnode *dvp = ap->a_dvp;
	struct componentname *cnp = ap->a_cnp;
	const bool last = (cnp->cn_flags & ISLASTCN) != 0;
	int error;

	*ap->a_vpp = NULL;
	error = VOP_ACCESS(dvp, VEXEC, cnp->cn_cred);
	if (error)
		return error;
	if (last && nb_rdonly(dvp) &&
	    (cnp->cn_nameiop == DELETE || cnp->cn_nameiop == RENAME))
		return EROFS;

	if (cnp->cn_namelen == 1 && cnp->cn_nameptr[0] == '.') {
		vref(dvp);
		*ap->a_vpp = dvp;
	} else
		error = nb_find_cached(dvp, cnp, ap->a_vpp);
	if (last)
		error = nb_lookup_last(dvp, cnp, error, *ap->a_vpp);
	if (error != 0 && *ap->a_vpp != NULL) {
		vrele(*ap->a_vpp);
		*ap->a_vpp = NULL;
	}
	return error;
}

/*
 * New names
 */

/* The file is there.  Without its list it would be open to too many. */
static int
nb_made(struct vnode *dvp, struct componentname *cnp, struct inode *ip,
    mode_t mode, struct acl *acl, struct vnode **vpp)
{
	int error;

	if (acl != NULL) {
		error = nb_acl_give(ip, mode, acl);
		if (error) {
			(void)xport_remove(VTONB(dvp)->ip, cnp->cn_nameptr,
			    cnp->cn_namelen, S_ISDIR(mode));
			nb_inode_rele(ip);
			return error;
		}
	}
	error = nb_vnode_of(dvp->v_mount, ip, vpp);
	if (error == 0)
		cache_enter(dvp, *vpp, cnp->cn_nameptr, cnp->cn_namelen,
		    cnp->cn_flags);
	return error;
}

static int
nb_make(struct vnode *dvp, struct componentname *cnp, const struct vattr *va,
    struct vnode **vpp)
{
	struct inode *dip = VTONB(dvp)->ip, *ip;
	mode_t mode = VTTOIF(va->va_type) | (va->va_mode & ALLPERMS);
	const bool dev = va->va_type == VBLK || va->va_type == VCHR;
	struct acl *acl;
	kauth_cred_t old;
	int error;

	*vpp = NULL;
	error = nb_acl_inherit(dip, &mode, &acl);
	if (error)
		return error;
	old = nb_cred_enter(cnp->cn_cred);
	error = nb_inode_create(dip, cnp->cn_nameptr, cnp->cn_namelen, mode,
	    dev ? major(va->va_rdev) : 0, dev ? minor(va->va_rdev) : 0, &ip);
	if (error == 0)
		error = nb_made(dvp, cnp, ip, mode, acl, vpp);
	else if (acl != NULL)
		acl_free(acl);
	nb_cred_exit(old);
	return error;
}

int
nb_vop_create(void *v)
{
	struct vop_create_v3_args *ap = v;

	return nb_make(ap->a_dvp, ap->a_cnp, ap->a_vap, ap->a_vpp);
}

int
nb_vop_mknod(void *v)
{
	struct vop_mknod_v3_args *ap = v;

	return nb_make(ap->a_dvp, ap->a_cnp, ap->a_vap, ap->a_vpp);
}

int
nb_vop_mkdir(void *v)
{
	struct vop_mkdir_v3_args *ap = v;

	return nb_make(ap->a_dvp, ap->a_cnp, ap->a_vap, ap->a_vpp);
}

int
nb_vop_symlink(void *v)
{
	struct vop_symlink_v3_args *ap = v;
	struct componentname *cnp = ap->a_cnp;
	struct inode *ip;
	kauth_cred_t old;
	int error;

	*ap->a_vpp = NULL;
	old = nb_cred_enter(cnp->cn_cred);
	error = xport_symlink(VTONB(ap->a_dvp)->ip, cnp->cn_nameptr,
	    cnp->cn_namelen, ap->a_target, &ip);
	nb_cred_exit(old);
	if (error)
		return error;
	return nb_made(ap->a_dvp, cnp, ip, S_IFLNK, NULL, ap->a_vpp);
}

int
nb_vop_link(void *v)
{
	struct vop_link_v2_args *ap = v;
	struct componentname *cnp = ap->a_cnp;
	struct vnode *vp = ap->a_vp;
	int error;

	error = vn_lock(vp, LK_EXCLUSIVE);
	if (error)
		return error;
	error = kauth_authorize_vnode(cnp->cn_cred, KAUTH_VNODE_ADD_LINK, vp,
	    ap->a_dvp, 0);
	if (error == 0)
		error = xport_link(VTONB(ap->a_dvp)->ip, cnp->cn_nameptr,
		    cnp->cn_namelen, VTONB(vp)->ip);
	VOP_UNLOCK(vp);
	return error;
}

/*
 * Names that go
 */
int
nb_vop_remove(void *v)
{
	struct vop_remove_v3_args *ap = v;
	struct componentname *cnp = ap->a_cnp;
	struct vnode *dvp = ap->a_dvp, *vp = ap->a_vp;
	struct nb_attr a;
	int error;

	if (vp->v_type == VDIR)
		error = EPERM;
	else
		error = xport_remove(VTONB(dvp)->ip, cnp->cn_nameptr,
		    cnp->cn_namelen, false);
	if (error == 0) {
		cache_purge(vp);
		nb_inode_attr(VTONB(vp)->ip, &a);
		ap->ctx_vp_new_nlink = a.nlink;
	}
	if (vp == dvp)
		vrele(vp);
	else
		vput(vp);
	return error;
}

int
nb_vop_rmdir(void *v)
{
	struct vop_rmdir_v2_args *ap = v;
	struct componentname *cnp = ap->a_cnp;
	struct vnode *dvp = ap->a_dvp, *vp = ap->a_vp;
	int error;

	KASSERT(vp != dvp);
	error = xport_remove(VTONB(dvp)->ip, cnp->cn_nameptr, cnp->cn_namelen,
	    true);
	if (error == 0) {
		cache_purge(dvp);
		cache_purge(vp);
	}
	vput(vp);
	return error;
}
