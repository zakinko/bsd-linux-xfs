/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Vnode operations, for reading only.  See NOTES.md.
 */

#include <sys/cdefs.h>

#include "nb_node.h"

#include <sys/buf.h>
#include <sys/dirent.h>
#include <sys/extattr.h>
#include <sys/kauth.h>
#include <sys/kmem.h>
#include <sys/malloc.h>
#include <sys/namei.h>
#include <sys/stat.h>
#include <sys/unistd.h>

#include <miscfs/fifofs/fifo.h>
#include <miscfs/specfs/specdev.h>

#include <uvm/uvm_extern.h>

/*
 * Names
 */

/* The caller has looked for "." and in the name cache. */
static int
nb_find(struct vnode *dvp, struct componentname *cnp, struct vnode **vpp)
{
	struct inode *ip;
	uint64_t ino;
	int error;

	error = xport_lookup(VTONB(dvp)->ip, cnp->cn_nameptr, cnp->cn_namelen,
	    &ip);
	if (error)
		return error;
	/* While we have this one the number does not get another meaning. */
	ino = nb_inode_ino(ip);
	error = vcache_get(dvp->v_mount, &ino, sizeof(ino), vpp);
	nb_inode_rele(ip);
	return error;
}

static int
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
	if (last && (cnp->cn_nameiop == DELETE || cnp->cn_nameiop == RENAME))
		return EROFS;

	if (cnp->cn_namelen == 1 && cnp->cn_nameptr[0] == '.') {
		vref(dvp);
		*ap->a_vpp = dvp;
		return 0;
	}
	if (cache_lookup(dvp, cnp->cn_nameptr, cnp->cn_namelen,
	    cnp->cn_nameiop, cnp->cn_flags, NULL, ap->a_vpp))
		error = *ap->a_vpp == NULL ? ENOENT : 0;
	else {
		error = nb_find(dvp, cnp, ap->a_vpp);
		if (error == 0 || error == ENOENT)
			cache_enter(dvp, *ap->a_vpp, cnp->cn_nameptr,
			    cnp->cn_namelen, cnp->cn_flags);
	}
	if (error == ENOENT && last && cnp->cn_nameiop == CREATE)
		error = EROFS;
	return error;
}

/* Entries on their way to the caller of readdir. */
struct nb_dirbuf {
	char		*buf;
	size_t		 size;
	size_t		 used;
	off_t		*cookies;	/* or NULL */
	int		 ncookies;
	bool		 full;
};

#define NB_DIRBUF_MAX	(64 * 1024)

/*
 * NetBSD wants to know where the next entry is, and only the next call tells.
 */
static bool
nb_dirbuf_add(void *arg, const char *name, size_t len, uint64_t pos,
    uint64_t ino, unsigned int type)
{
	struct nb_dirbuf *b = arg;
	struct dirent *d = (struct dirent *)(b->buf + b->used);
	const size_t reclen = _DIRENT_RECLEN(d, len);

	if (b->cookies != NULL && b->ncookies > 0)
		b->cookies[b->ncookies - 1] = pos;
	if (len >= sizeof(d->d_name) || reclen > b->size - b->used) {
		b->full = true;
		return false;
	}
	memset(d, 0, reclen);
	d->d_fileno = ino;
	d->d_reclen = reclen;
	d->d_namlen = len;
	d->d_type = type;	/* everybody has the same numbers */
	memcpy(d->d_name, name, len);
	b->used += reclen;
	b->ncookies++;
	return true;
}

static int
nb_readdir(struct inode *ip, struct uio *uio, struct nb_dirbuf *b)
{
	uint64_t pos = uio->uio_offset;
	int error;

	error = nb_inode_readdir(ip, &pos, nb_dirbuf_add, b);
	if (error)
		return error;
	if (b->full && b->used == 0)
		return EINVAL;
	if (b->cookies != NULL && b->ncookies > 0)
		b->cookies[b->ncookies - 1] = pos;
	error = uiomove(b->buf, b->used, uio);
	uio->uio_offset = pos;
	return error;
}

static int
nb_vop_readdir(void *v)
{
	struct vop_readdir_args *ap = v;
	struct uio *uio = ap->a_uio;
	struct nb_dirbuf b;
	int error;

	if (ap->a_vp->v_type != VDIR)
		return ENOTDIR;
	if (uio->uio_offset < 0)
		return EINVAL;
	memset(&b, 0, sizeof(b));
	b.size = MIN(uio->uio_resid, NB_DIRBUF_MAX);
	if (b.size < _DIRENT_MINSIZE((struct dirent *)NULL))
		return EINVAL;
	b.buf = kmem_alloc(b.size, KM_SLEEP);
	if (ap->a_ncookies != NULL)
		b.cookies = malloc(b.size /
		    _DIRENT_MINSIZE((struct dirent *)NULL) * sizeof(off_t),
		    M_TEMP, M_WAITOK);

	error = nb_readdir(VTONB(ap->a_vp)->ip, uio, &b);
	kmem_free(b.buf, b.size);
	if (error) {
		if (b.cookies != NULL)
			free(b.cookies, M_TEMP);
		return error;
	}
	if (ap->a_eofflag != NULL)
		*ap->a_eofflag = !b.full;
	if (ap->a_ncookies != NULL) {
		*ap->a_cookies = b.cookies;
		*ap->a_ncookies = b.ncookies;
	}
	return 0;
}

static int
nb_vop_readlink(void *v)
{
	struct vop_readlink_args *ap = v;
	char *target;
	int error;

	if (ap->a_vp->v_type != VLNK)
		return EINVAL;
	error = xport_readlink(VTONB(ap->a_vp)->ip, &target);
	if (error)
		return error;
	error = uiomove(target, strlen(target), ap->a_uio);
	nb_inode_free(target);
	return error;
}

/*
 * Who may do what
 */

/*
 * A file whose list cannot be read or does not make sense is nobody's but the
 * superuser's: mode bits alone would let in people whom the list keeps out.
 */
static int
nb_acl_read(struct nb_node *n)
{
	struct nb_ace *ace;
	struct acl *acl;
	unsigned int count, i;
	int error;

	ace = kmem_alloc(ACL_MAX_ENTRIES * sizeof(*ace), KM_SLEEP);
	error = nb_inode_acl(n->ip, ace, ACL_MAX_ENTRIES, &count);
	if (error || count == 0)
		goto out;
	acl = acl_alloc(M_WAITOK | M_ZERO);
	acl->acl_maxcnt = ACL_MAX_ENTRIES;
	acl->acl_cnt = count;
	for (i = 0; i < count; i++) {
		acl->acl_entry[i].ae_tag = ace[i].tag;
		acl->acl_entry[i].ae_perm = ace[i].perm;
		acl->acl_entry[i].ae_id =
		    ace[i].tag == ACL_USER || ace[i].tag == ACL_GROUP ?
		    ace[i].id : ACL_UNDEFINED_ID;
	}
	error = acl_posix1e_check(acl);
	if (error)
		acl_free(acl);
	else
		n->acl = acl;
out:
	kmem_free(ace, ACL_MAX_ENTRIES * sizeof(*ace));
	return error;
}

/* Nothing changes a list as long as nothing can be written. */
static int
nb_acl_get(struct nb_node *n, struct acl **aclp)
{
	int error = 0;

	mutex_enter(&n->acllock);
	if (!n->aclknown) {
		error = nb_acl_read(n);
		n->aclknown = error == 0;
	}
	*aclp = n->acl;
	mutex_exit(&n->acllock);
	return error;
}

static int
nb_can_access(struct vnode *vp, const struct nb_attr *a, accmode_t accmode,
    kauth_cred_t cred)
{
	struct acl *acl;

	if (nb_acl_get(VTONB(vp), &acl) != 0)
		return EACCES;
	if (acl != NULL)
		return genfs_can_access_acl_posix1e(vp, cred, a->uid, a->gid,
		    a->mode & ALLPERMS, acl, accmode);
	return genfs_can_access(vp, cred, a->uid, a->gid, a->mode & ALLPERMS,
	    NULL, accmode);
}

static int
nb_vop_access(void *v)
{
	struct vop_access_args *ap = v;
	struct vnode *vp = ap->a_vp;
	struct nb_attr a;
	int error;

	/* A device or pipe may be written to all the same. */
	if ((ap->a_accmode & VWRITE) != 0 &&
	    (vp->v_type == VREG || vp->v_type == VDIR || vp->v_type == VLNK))
		return EROFS;
	error = nb_inode_getattr(VTONB(vp)->ip, &a);
	if (error)
		return error;
	return kauth_authorize_vnode(ap->a_cred,
	    KAUTH_ACCESS_ACTION(ap->a_accmode, vp->v_type, a.mode & ALLPERMS),
	    vp, NULL, nb_can_access(vp, &a, ap->a_accmode, ap->a_cred));
}

/*
 * Attributes
 */
static struct timespec
nb_timespec(struct nb_time t)
{

	return (struct timespec){ .tv_sec = t.sec, .tv_nsec = t.nsec };
}

static int
nb_vop_getattr(void *v)
{
	struct vop_getattr_args *ap = v;
	struct vnode *vp = ap->a_vp;
	struct vattr *va = ap->a_vap;
	struct nb_attr a;
	int error;

	error = nb_inode_getattr(VTONB(vp)->ip, &a);
	if (error)
		return error;
	va->va_type = vp->v_type;
	va->va_mode = a.mode & ALLPERMS;
	va->va_nlink = a.nlink;
	va->va_uid = a.uid;
	va->va_gid = a.gid;
	va->va_fsid = vp->v_mount->mnt_stat.f_fsidx.__fsid_val[0];
	va->va_fileid = a.ino;
	va->va_size = a.size;
	va->va_blocksize = a.blksize;
	va->va_atime = nb_timespec(a.atime);
	va->va_mtime = nb_timespec(a.mtime);
	va->va_ctime = nb_timespec(a.ctime);
	va->va_birthtime = nb_timespec(a.btime);
	va->va_gen = a.gen;
	va->va_flags = 0;
	va->va_rdev = vp->v_type == VBLK || vp->v_type == VCHR ?
	    makedev(a.rmajor, a.rminor) : NODEV;
	va->va_bytes = a.blocks << DEV_BSHIFT;
	va->va_filerev = a.change;
	va->va_vaflags = 0;
	return 0;
}

/* Opening a device with O_TRUNC sets its size, which means nothing. */
static int
nb_vop_setattr(void *v)
{
	struct vop_setattr_args *ap = v;
	const struct vattr *va = ap->a_vap;

	if (va->va_flags != (u_long)VNOVAL || va->va_uid != (uid_t)VNOVAL ||
	    va->va_gid != (gid_t)VNOVAL || va->va_atime.tv_sec != VNOVAL ||
	    va->va_mtime.tv_sec != VNOVAL || va->va_mode != (mode_t)VNOVAL)
		return EROFS;
	if (va->va_size == (u_quad_t)VNOVAL)
		return 0;
	switch (ap->a_vp->v_type) {
	case VDIR:
		return EISDIR;
	case VREG:
	case VLNK:
		return EROFS;
	default:
		return 0;
	}
}

static int
nb_vop_pathconf(void *v)
{
	struct vop_pathconf_args *ap = v;

	switch (ap->a_name) {
	case _PC_LINK_MAX:
		*ap->a_retval = INT32_MAX;
		return 0;
	case _PC_NAME_MAX:
		*ap->a_retval = ap->a_vp->v_mount->mnt_stat.f_namemax;
		return 0;
	case _PC_PATH_MAX:
		*ap->a_retval = PATH_MAX;
		return 0;
	case _PC_PIPE_BUF:
		*ap->a_retval = PIPE_BUF;
		return 0;
	case _PC_CHOWN_RESTRICTED:
	case _PC_NO_TRUNC:
	case _PC_SYNC_IO:
		*ap->a_retval = 1;
		return 0;
	case _PC_FILESIZEBITS:
		*ap->a_retval = 64;
		return 0;
	default:
		return genfs_pathconf(ap);
	}
}

/*
 * Extended attributes.  As in ext2fs, names keep the prefixes they have on
 * Linux, and all but "user." are in the system's name space.
 */
static bool
nb_xattr_visible(const char *name, int ns)
{
	const bool user = strncmp(name, "user.", 5) == 0;

	return user == (ns == EXTATTR_NAMESPACE_USER);
}

static int
nb_xattr_check(struct vnode *vp, int ns, struct uio *uio, kauth_cred_t cred)
{

	if (uio != NULL && uio->uio_offset != 0)
		return ENXIO;
	return genfs_can_extattr(vp, cred, VREAD, ns);
}

static int
nb_vop_getextattr(void *v)
{
	struct vop_getextattr_args *ap = v;
	struct inode *ip = VTONB(ap->a_vp)->ip;
	size_t len = 0, space;
	void *buf;
	int error;

	error = nb_xattr_check(ap->a_vp, ap->a_attrnamespace, ap->a_uio,
	    ap->a_cred);
	if (error)
		return error;
	if (!nb_xattr_visible(ap->a_name, ap->a_attrnamespace))
		return ENOATTR;
	error = xport_getxattr(ip, ap->a_name, NULL, &len);
	if (error)
		return error;
	if (ap->a_size != NULL)
		*ap->a_size = len;
	if (ap->a_uio == NULL || len == 0)
		return 0;

	space = len;
	buf = kmem_alloc(space, KM_SLEEP);
	error = xport_getxattr(ip, ap->a_name, buf, &len);
	if (error == 0)
		error = uiomove(buf, len, ap->a_uio);
	kmem_free(buf, space);
	return error;
}

/* Gives one name in the way asked for. */
static int
nb_xattr_name(const char *name, struct vop_listextattr_args *ap)
{
	const size_t len = strlen(name);
	const uint8_t len8 = len;
	int error;

	if (ap->a_size != NULL)
		*ap->a_size += len + 1;
	if (ap->a_uio == NULL)
		return 0;
	if ((ap->a_flag & EXTATTR_LIST_LENPREFIX) == 0)
		return uiomove(__UNCONST(name), len + 1, ap->a_uio);
	if (len > UINT8_MAX)
		return ERANGE;
	error = uiomove(__UNCONST(&len8), 1, ap->a_uio);
	if (error)
		return error;
	return uiomove(__UNCONST(name), len, ap->a_uio);
}

static int
nb_vop_listextattr(void *v)
{
	struct vop_listextattr_args *ap = v;
	struct inode *ip = VTONB(ap->a_vp)->ip;
	size_t len = 0, off, space;
	char *names;
	int error;

	error = nb_xattr_check(ap->a_vp, ap->a_attrnamespace, ap->a_uio,
	    ap->a_cred);
	if (error)
		return error;
	if (ap->a_size != NULL)
		*ap->a_size = 0;
	error = xport_listxattr(ip, NULL, &len);
	if (error || len == 0)
		return error;

	space = len;
	names = kmem_alloc(space, KM_SLEEP);
	error = xport_listxattr(ip, names, &len);
	for (off = 0; error == 0 && off < len; off += strlen(names + off) + 1) {
		if (nb_xattr_visible(names + off, ap->a_attrnamespace))
			error = nb_xattr_name(names + off, ap);
	}
	kmem_free(names, space);
	return error;
}

/*
 * Data
 */
static int
nb_vop_read(void *v)
{
	struct vop_read_args *ap = v;
	struct vnode *vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	const int advice = IO_ADV_DECODE(ap->a_ioflag);
	vsize_t len;
	int error = 0;

	if (vp->v_type == VDIR)
		return EISDIR;
	if (vp->v_type != VREG || uio->uio_offset < 0)
		return EINVAL;
	while (error == 0 && uio->uio_resid > 0 &&
	    uio->uio_offset < vp->v_size) {
		len = MIN((size_t)(vp->v_size - uio->uio_offset),
		    uio->uio_resid);
		error = ubc_uiomove(&vp->v_uobj, uio, len, advice,
		    UBC_READ | UBC_PARTIALOK | UBC_VNODE_FLAGS(vp));
	}
	return error;
}

/*
 * genfs_getpages() sends its requests to the device named here, so a file on
 * a realtime device needs nothing more.
 */
static int
nb_vop_bmap(void *v)
{
	struct vop_bmap_args *ap = v;
	struct vnode *vp = ap->a_vp;
	struct os_mount *m = VFSTONB(vp->v_mount);
	const int shift = vp->v_mount->mnt_fs_bshift;
	const uint64_t span = MAX((uint64_t)MAXPHYS, (uint64_t)1 << shift);
	struct nb_map map;
	int error;

	if (vp->v_type != VREG)
		return EOPNOTSUPP;
	if (ap->a_bn < 0 || ap->a_bn > (INT64_MAX - (int64_t)span) >> shift)
		return EFBIG;
	error = nb_inode_map(VTONB(vp)->ip, (uint64_t)ap->a_bn << shift, span,
	    &map);
	if (error)
		return error;
	if (ap->a_vpp != NULL)
		*ap->a_vpp = nb_bdev_vnode(map.bdev != NULL ? map.bdev :
		    m->bdev);
	if (ap->a_bnp != NULL)
		*ap->a_bnp = map.bdev != NULL ? (daddr_t)btodb(map.disk) :
		    -1;
	if (ap->a_runp != NULL)
		*ap->a_runp = MAX(MIN(map.length, span) >> shift, 1) - 1;
	return 0;
}

static int
nb_vop_advlock(void *v)
{
	struct vop_advlock_args *ap = v;

	return lf_advlock(ap, &VTONB(ap->a_vp)->lockf, ap->a_vp->v_size);
}

/*
 * The end of a vnode
 */
static int
nb_vop_inactive(void *v)
{
	struct vop_inactive_v2_args *ap = v;

	*ap->a_recycle = xport_inode_dontcache(VTONB(ap->a_vp)->ip);
	return 0;
}

static int
nb_vop_reclaim(void *v)
{
	struct vop_reclaim_v2_args *ap = v;
	struct vnode *vp = ap->a_vp;
	struct nb_node *n = VTONB(vp);

	VOP_UNLOCK(vp);
	genfs_node_destroy(vp);
	vp->v_data = NULL;
	xport_inode_detach(n->ip);
	nb_inode_rele(n->ip);
	nb_node_free(n);
	return 0;
}

static int
nb_vop_print(void *v)
{
	struct vop_print_args *ap = v;

	printf("xfs, inode %ju\n", (uintmax_t)VTONB(ap->a_vp)->ino);
	return 0;
}

/* What files, devices and pipes have in common. */
#define NB_COMMON_ENTRIES						\
	{ &vop_default_desc,		vn_default_error },		\
	{ &vop_access_desc,		nb_vop_access },		\
	{ &vop_accessx_desc,		genfs_accessx },		\
	{ &vop_getattr_desc,		nb_vop_getattr },		\
	{ &vop_setattr_desc,		nb_vop_setattr },		\
	{ &vop_fcntl_desc,		genfs_fcntl },			\
	{ &vop_inactive_desc,		nb_vop_inactive },		\
	{ &vop_reclaim_desc,		nb_vop_reclaim },		\
	{ &vop_lock_desc,		genfs_lock },			\
	{ &vop_unlock_desc,		genfs_unlock },			\
	{ &vop_islocked_desc,		genfs_islocked },		\
	{ &vop_print_desc,		nb_vop_print },			\
	{ &vop_bwrite_desc,		vn_bwrite },			\
	{ &vop_getextattr_desc,		nb_vop_getextattr },		\
	{ &vop_listextattr_desc,	nb_vop_listextattr }

int (**nb_vnodeop_p)(void *);
static const struct vnodeopv_entry_desc nb_vnodeop_entries[] = {
	NB_COMMON_ENTRIES,
	{ &vop_parsepath_desc,		genfs_parsepath },
	{ &vop_lookup_desc,		nb_vop_lookup },
	{ &vop_readdir_desc,		nb_vop_readdir },
	{ &vop_readlink_desc,		nb_vop_readlink },
	{ &vop_abortop_desc,		genfs_abortop },
	{ &vop_open_desc,		genfs_nullop },
	{ &vop_close_desc,		genfs_nullop },
	{ &vop_read_desc,		nb_vop_read },
	{ &vop_bmap_desc,		nb_vop_bmap },
	{ &vop_getpages_desc,		genfs_getpages },
	{ &vop_putpages_desc,		genfs_putpages },
	{ &vop_mmap_desc,		genfs_mmap },
	{ &vop_seek_desc,		genfs_seek },
	{ &vop_poll_desc,		genfs_poll },
	{ &vop_kqfilter_desc,		genfs_kqfilter },
	{ &vop_ioctl_desc,		genfs_enoioctl },
	{ &vop_revoke_desc,		genfs_revoke },
	{ &vop_fsync_desc,		genfs_nullop },
	{ &vop_pathconf_desc,		nb_vop_pathconf },
	{ &vop_advlock_desc,		nb_vop_advlock },
	/* These have to let go of what they are given. */
	{ &vop_link_desc,		genfs_erofs_link },
	{ &vop_symlink_desc,		genfs_erofs_symlink },
	{ NULL, NULL }
};
const struct vnodeopv_desc nb_vnodeop_opv_desc = {
	&nb_vnodeop_p, nb_vnodeop_entries
};

int (**nb_specop_p)(void *);
static const struct vnodeopv_entry_desc nb_specop_entries[] = {
	NB_COMMON_ENTRIES,
	GENFS_SPECOP_ENTRIES,
	{ &vop_close_desc,		spec_close },
	{ &vop_read_desc,		spec_read },
	{ &vop_write_desc,		spec_write },
	{ &vop_fsync_desc,		spec_fsync },
	{ NULL, NULL }
};
const struct vnodeopv_desc nb_specop_opv_desc = {
	&nb_specop_p, nb_specop_entries
};

int (**nb_fifoop_p)(void *);
static const struct vnodeopv_entry_desc nb_fifoop_entries[] = {
	NB_COMMON_ENTRIES,
	GENFS_FIFOOP_ENTRIES,
	{ &vop_close_desc,		vn_fifo_bypass },
	{ &vop_read_desc,		vn_fifo_bypass },
	{ &vop_write_desc,		vn_fifo_bypass },
	{ &vop_fsync_desc,		vn_fifo_bypass },
	{ &vop_strategy_desc,		vn_fifo_bypass },
	{ NULL, NULL }
};
const struct vnodeopv_desc nb_fifoop_opv_desc = {
	&nb_fifoop_p, nb_fifoop_entries
};
