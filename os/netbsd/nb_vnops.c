/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Vnode operations on files.  Those on names are in nb_names.c, and those on
 * pages in nb_pageio.c.  See NOTES.md.
 */

#include <sys/cdefs.h>

#include "nb_node.h"

#include <sys/atomic.h>
#include <sys/buf.h>
#include <sys/dirent.h>
#include <sys/extattr.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/kmem.h>
#include <sys/malloc.h>
#include <sys/namei.h>
#include <sys/resourcevar.h>
#include <sys/signalvar.h>
#include <sys/stat.h>
#include <sys/unistd.h>

#include <miscfs/fifofs/fifo.h>
#include <miscfs/specfs/specdev.h>

#include <uvm/uvm_extern.h>

#define NB_XATTR_MAX	(64 * 1024)	/* of one value, as for Linux */

/*
 * Reading directories and links
 */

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
	const bool data = vp->v_type == VREG || vp->v_type == VDIR ||
	    vp->v_type == VLNK;
	struct nb_attr a;
	int error;

	/* A device or pipe may be written to all the same. */
	if ((ap->a_accmode & VWRITE) != 0 && data && nb_rdonly(vp))
		return EROFS;
	error = nb_inode_getattr(VTONB(vp)->ip, &a);
	if (error)
		return error;
	if ((ap->a_accmode & VWRITE) != 0 && a.immutable)
		return EPERM;
	return kauth_authorize_vnode(ap->a_cred,
	    KAUTH_ACCESS_ACTION(ap->a_accmode, vp->v_type, a.mode & ALLPERMS),
	    vp, NULL, nb_can_access(vp, &a, ap->a_accmode, ap->a_cred));
}

/*
 * XFS leaves space past the end of a file that is open for writing.  revoke(2)
 * takes a vnode away without closing it, so the count is ours as well.
 */
static int
nb_vop_open(void *v)
{
	struct vop_open_args *ap = v;
	struct nb_node *n = VTONB(ap->a_vp);
	struct nb_attr a;
	int error;

	if (ap->a_vp->v_type != VREG || (ap->a_mode & FWRITE) == 0)
		return 0;
	error = nb_inode_getattr(n->ip, &a);
	if (error)
		return error;
	if (a.append && (ap->a_mode & O_APPEND) == 0)
		return EPERM;
	atomic_inc_uint(&n->nwriters);
	xport_inode_open_write(n->ip);
	return 0;
}

static int
nb_vop_close(void *v)
{
	struct vop_close_args *ap = v;
	struct nb_node *n = VTONB(ap->a_vp);
	const bool written = (ap->a_fflag & FWRITE) != 0;

	if (ap->a_vp->v_type != VREG)
		return 0;
	if (written) {
		KASSERT(n->nwriters > 0);
		atomic_dec_uint(&n->nwriters);
		xport_inode_close_write(n->ip);
	}
	xport_release(n->ip, written);
	return 0;
}

/*
 * Attributes
 */
static struct timespec
nb_timespec(struct nb_time t)
{

	return (struct timespec){ .tv_sec = t.sec, .tv_nsec = t.nsec };
}

#define NB_VFLAGS	(SF_IMMUTABLE | SF_APPEND | UF_NODUMP)

static u_long
nb_vflags(const struct nb_attr *a)
{

	return (a->immutable ? SF_IMMUTABLE : 0) |
	    (a->append ? SF_APPEND : 0) | (a->nodump ? UF_NODUMP : 0);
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
	va->va_flags = nb_vflags(&a);
	va->va_rdev = vp->v_type == VBLK || vp->v_type == VCHR ?
	    makedev(a.rmajor, a.rminor) : NODEV;
	va->va_bytes = a.blocks << DEV_BSHIFT;
	va->va_filerev = a.change;
	va->va_vaflags = 0;
	return 0;
}

/*
 * As ufs_setattr(), but only for flags that XFS has a place for.  Those that
 * the owner of a file may set to protect it, such as UF_IMMUTABLE, are not
 * among them: the ones of XFS are the superuser's.
 */
static int
nb_setattr_flags(struct vnode *vp, u_long flags, kauth_cred_t cred)
{
	kauth_action_t action = KAUTH_VNODE_WRITE_FLAGS;
	struct nb_attr a;
	bool system;
	int error;

	if ((flags & ~(u_long)NB_VFLAGS) != 0)
		return EOPNOTSUPP;
	error = nb_inode_getattr(VTONB(vp)->ip, &a);
	if (error)
		return error;
	system = ((flags ^ nb_vflags(&a)) & SF_SETTABLE) != 0;
	if (a.immutable || a.append)
		action |= KAUTH_VNODE_HAS_SYSFLAGS;
	if (system)
		action |= KAUTH_VNODE_WRITE_SYSFLAGS;
	error = kauth_authorize_vnode(cred, action, vp, NULL,
	    genfs_can_chflags(vp, cred, a.uid, system));
	if (error)
		return error;
	return nb_inode_setflags(VTONB(vp)->ip,
	    ((flags & SF_IMMUTABLE) != 0 ? NB_FLAG_IMMUTABLE : 0) |
	    ((flags & SF_APPEND) != 0 ? NB_FLAG_APPEND : 0) |
	    ((flags & UF_NODUMP) != 0 ? NB_FLAG_NODUMP : 0));
}

/* Zero or an error; whether the caller may change what the vattr says. */
static int
nb_setattr_check(struct vnode *vp, const struct vattr *va,
    const struct nb_attr *new, unsigned int what, kauth_cred_t cred)
{
	struct nb_attr a;
	int error = 0;

	nb_inode_attr(VTONB(vp)->ip, &a);
	if ((what & (NB_SET_UID | NB_SET_GID)) != 0)
		error = kauth_authorize_vnode(cred,
		    KAUTH_VNODE_CHANGE_OWNERSHIP, vp, NULL,
		    genfs_can_chown(vp, cred, a.uid, a.gid,
		    (what & NB_SET_UID) != 0 ? new->uid : a.uid,
		    (what & NB_SET_GID) != 0 ? new->gid : a.gid));
	if (error == 0 && (what & (NB_SET_ATIME | NB_SET_MTIME)) != 0)
		error = kauth_authorize_vnode(cred, KAUTH_VNODE_WRITE_TIMES,
		    vp, NULL, genfs_can_chtimes(vp, cred, a.uid,
		    va->va_vaflags));
	if (error == 0 && (what & NB_SET_MODE) != 0)
		error = kauth_authorize_vnode(cred,
		    KAUTH_VNODE_WRITE_SECURITY, vp, NULL,
		    genfs_can_chmod(vp, cred, a.uid, a.gid, new->mode));
	return error;
}

static struct nb_time
nb_time_of(struct timespec ts)
{

	return (struct nb_time){ .sec = ts.tv_sec, .nsec = ts.tv_nsec };
}

/* What a vattr asks for. */
static unsigned int
nb_setattr_parse(const struct vattr *va, struct nb_attr *a)
{
	unsigned int what = 0;

	memset(a, 0, sizeof(*a));
	if (va->va_uid != (uid_t)VNOVAL) {
		what |= NB_SET_UID;
		a->uid = va->va_uid;
	}
	if (va->va_gid != (gid_t)VNOVAL) {
		what |= NB_SET_GID;
		a->gid = va->va_gid;
	}
	if (va->va_mode != (mode_t)VNOVAL) {
		what |= NB_SET_MODE;
		a->mode = va->va_mode & ALLPERMS;
	}
	if (va->va_atime.tv_sec != VNOVAL) {
		what |= NB_SET_ATIME;
		a->atime = nb_time_of(va->va_atime);
	}
	if (va->va_mtime.tv_sec != VNOVAL) {
		what |= NB_SET_MTIME;
		a->mtime = nb_time_of(va->va_mtime);
	}
	return what;
}

/* Opening a device with O_TRUNC sets its size, which means nothing. */
static int
nb_setattr_size(struct vnode *vp, u_quad_t size)
{
	struct nb_attr a = { .size = size };

	switch (vp->v_type) {
	case VDIR:
		return EISDIR;
	case VREG:
		break;
	case VLNK:
		return EINVAL;
	default:
		return 0;
	}
	if (nb_rdonly(vp))
		return EROFS;
	if (size > INT64_MAX)
		return EINVAL;
	if (size > (u_quad_t)nb_file_vsize(vp->v_mount, INT64_MAX))
		return EFBIG;
	return nb_inode_setattr(VTONB(vp)->ip, NB_SET_SIZE, &a);
}

/*
 * utimes(2) may also set the time a file was made, which XFS has no way to
 * change, so that is not an error.
 */
static int
nb_vop_setattr(void *v)
{
	struct vop_setattr_args *ap = v;
	const struct vattr *va = ap->a_vap;
	struct vnode *vp = ap->a_vp;
	struct nb_node *n = VTONB(vp);
	struct nb_attr a;
	unsigned int what;
	kauth_cred_t old;
	int error;

	if (va->va_type != VNON || va->va_nlink != (nlink_t)VNOVAL ||
	    va->va_fsid != (dev_t)VNOVAL || va->va_fileid != (ino_t)VNOVAL ||
	    va->va_blocksize != VNOVAL || va->va_rdev != (dev_t)VNOVAL ||
	    va->va_bytes != (u_quad_t)VNOVAL || va->va_gen != (u_long)VNOVAL)
		return EINVAL;
	what = nb_setattr_parse(va, &a);
	if (nb_rdonly(vp) && (what != 0 || va->va_flags != (u_long)VNOVAL))
		return EROFS;
	if (va->va_flags != (u_long)VNOVAL) {
		error = nb_setattr_flags(vp, va->va_flags, ap->a_cred);
		if (error || (va->va_flags & (SF_IMMUTABLE | SF_APPEND)) != 0)
			return error;
	}

	error = nb_setattr_check(vp, va, &a, what, ap->a_cred);
	if (error)
		return error;
	old = nb_cred_enter(ap->a_cred);
	if (va->va_size != (u_quad_t)VNOVAL)
		error = nb_setattr_size(vp, va->va_size);
	if (error == 0 && what != 0)
		error = nb_inode_setattr(n->ip, what, &a);
	if (error == 0 && (what & NB_SET_MODE) != 0)
		error = nb_acl_chmod(n, a.mode);
	nb_cred_exit(old);
	return error;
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
	case _PC_ACL_NFS4:
		*ap->a_retval = 0;
		return 0;
	case _PC_ACL_PATH_MAX:
		*ap->a_retval = ACL_MAX_ENTRIES;
		return 0;
	case _PC_ACL_EXTENDED:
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
nb_xattr_check(struct vnode *vp, int ns, struct uio *uio, kauth_cred_t cred,
    accmode_t accmode)
{

	if (uio != NULL && uio->uio_offset != 0)
		return ENXIO;
	return genfs_can_extattr(vp, cred, accmode, ns);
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
	    ap->a_cred, VREAD);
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
	    ap->a_cred, VREAD);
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

/* A list of permissions may be among them.  Without data, name goes. */
static int
nb_xattr_change(struct vnode *vp, int ns, const char *name, const void *data,
    size_t len, kauth_cred_t cred)
{
	struct nb_node *n = VTONB(vp);
	kauth_cred_t old;
	int error;

	if (!nb_xattr_visible(name, ns))
		return EINVAL;
	old = nb_cred_enter(cred);
	error = xport_setxattr(n->ip, name, data, len, 0);
	nb_cred_exit(old);
	nb_acl_forget(n);
	return error;
}

static int
nb_vop_setextattr(void *v)
{
	struct vop_setextattr_args *ap = v;
	struct uio *uio = ap->a_uio;
	size_t len;
	void *buf;
	int error;

	if (nb_rdonly(ap->a_vp))
		return EROFS;
	/* This was a way to remove one, and is not any more. */
	if (uio == NULL)
		return EINVAL;
	error = nb_xattr_check(ap->a_vp, ap->a_attrnamespace, uio, ap->a_cred,
	    VWRITE);
	if (error)
		return error;
	len = uio->uio_resid;
	if (len > NB_XATTR_MAX)
		return E2BIG;

	buf = kmem_alloc(len + 1, KM_SLEEP);
	error = uiomove(buf, len, uio);
	if (error == 0)
		error = nb_xattr_change(ap->a_vp, ap->a_attrnamespace,
		    ap->a_name, buf, len, ap->a_cred);
	kmem_free(buf, len + 1);
	return error;
}

static int
nb_vop_deleteextattr(void *v)
{
	struct vop_deleteextattr_args *ap = v;
	int error;

	if (nb_rdonly(ap->a_vp))
		return EROFS;
	error = nb_xattr_check(ap->a_vp, ap->a_attrnamespace, NULL,
	    ap->a_cred, VWRITE);
	if (error)
		return error;
	return nb_xattr_change(ap->a_vp, ap->a_attrnamespace, ap->a_name,
	    NULL, 0, ap->a_cred);
}

/*
 * Data.  XFS takes its locks and comes back through os_vn_read() and
 * os_vn_write() in nb_pages.c.
 */
static int
nb_vop_read(void *v)
{
	struct vop_read_args *ap = v;
	struct uio *uio = ap->a_uio;
	struct os_uio u = { uio, IO_ADV_DECODE(ap->a_ioflag), 0 };
	int64_t pos = uio->uio_offset;
	size_t done = 1;
	int error = 0;

	if (ap->a_vp->v_type == VDIR)
		return EISDIR;
	if (ap->a_vp->v_type != VREG || pos < 0)
		return EINVAL;
	while (error == 0 && done > 0 && uio->uio_resid > 0 &&
	    pos < ap->a_vp->v_size)
		error = xport_read(VTONB(ap->a_vp)->ip, &u, &pos,
		    uio->uio_resid, &done);
	return error;
}

/* Has the process been told how large its files may get? */
static bool
nb_over_limit(const struct uio *uio)
{
	const struct proc *p = curproc;

	if (uio->uio_offset + uio->uio_resid <=
	    p->p_rlimit[RLIMIT_FSIZE].rlim_cur)
		return false;
	mutex_enter(&proc_lock);
	psignal(curproc, SIGXFSZ);
	mutex_exit(&proc_lock);
	return true;
}

static int
nb_write(struct vnode *vp, struct uio *uio, int ioflag)
{
	const bool append = (ioflag & IO_APPEND) != 0;
	const bool sync = (ioflag & IO_SYNC) == IO_SYNC;
	const bool dsync = (ioflag & (IO_SYNC | IO_DSYNC)) != 0;
	struct os_uio u = { uio, 0, 0 };
	int64_t pos = uio->uio_offset;
	size_t done = 1;
	int error = 0;

	/* After a part of it the next call tells what stopped it. */
	while (error == 0 && done > 0 && uio->uio_resid > 0)
		error = nb_inode_write(VTONB(vp)->ip, &u, &pos,
		    uio->uio_resid, append, dsync, sync, &done);
	return error;
}

/*
 * With IO_UNIT all is written or nothing, as in ufs_readwrite.c.  Callers like
 * the file server do not look at how much it was.
 */
static void
nb_write_undo(struct vnode *vp, struct uio *uio, off_t offset, size_t resid,
    off_t size)
{
	struct nb_attr a = { .size = size };

	if (vp->v_size > size)
		(void)nb_inode_setattr(VTONB(vp)->ip, NB_SET_SIZE, &a);
	uio->uio_offset = offset;
	uio->uio_resid = resid;
}

static int
nb_vop_write(void *v)
{
	struct vop_write_args *ap = v;
	struct vnode *vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	const off_t size = vp->v_size;
	const size_t resid = uio->uio_resid;
	kauth_cred_t old;
	off_t offset;
	int error;

	if (vp->v_type != VREG)
		return vp->v_type == VDIR ? EISDIR : EINVAL;
	if ((ap->a_ioflag & IO_APPEND) != 0)
		uio->uio_offset = size;
	offset = uio->uio_offset;
	if (offset < 0)
		return EINVAL;
	if (resid == 0)
		return 0;
	if (resid > (uint64_t)nb_file_vsize(vp->v_mount, INT64_MAX) ||
	    offset > nb_file_vsize(vp->v_mount, INT64_MAX) - (off_t)resid ||
	    nb_over_limit(uio))
		return EFBIG;

	old = nb_cred_enter(ap->a_cred);
	error = nb_write(vp, uio, ap->a_ioflag);
	if (error != 0 && (ap->a_ioflag & IO_UNIT) != 0)
		nb_write_undo(vp, uio, offset, resid, size);
	nb_cred_exit(old);
	return error;
}

static int
nb_vop_fallocate(void *v)
{
	struct vop_fallocate_args *ap = v;

	if (nb_rdonly(ap->a_vp))
		return EROFS;
	if (ap->a_pos < 0 || ap->a_len < 0 || ap->a_pos >
	    nb_file_vsize(ap->a_vp->v_mount, INT64_MAX) - ap->a_len)
		return EFBIG;
	return nb_inode_allocate(VTONB(ap->a_vp)->ip, ap->a_pos, ap->a_len);
}

static int
nb_vop_fdiscard(void *v)
{
	struct vop_fdiscard_args *ap = v;

	if (nb_rdonly(ap->a_vp))
		return EROFS;
	return nb_inode_punch(VTONB(ap->a_vp)->ip, ap->a_pos, ap->a_len);
}

/*
 * Without FSYNC_WAIT, or with FSYNC_LAZY from the thread that does it every
 * now and then, only start to write.  When a vnode is reclaimed its data has
 * been written, and the log takes care of the rest.
 */
static int
nb_fsync(struct vnode *vp, int flags, off_t start, off_t end)
{

	if ((flags & FSYNC_RECLAIM) != 0)
		return 0;
	if ((flags & FSYNC_WAIT) != 0)
		return xport_fsync(VTONB(vp)->ip, start,
		    end == 0 ? OS_VN_EOF : end,
		    (flags & FSYNC_DATAONLY) != 0);
	if (vp->v_type != VREG)
		return 0;
	rw_enter(vp->v_uobj.vmobjlock, RW_WRITER);
	return VOP_PUTPAGES(vp, trunc_page(start), round_page(end),
	    PGO_CLEANIT);
}

static int
nb_vop_fsync(void *v)
{
	struct vop_fsync_args *ap = v;

	return nb_fsync(ap->a_vp, ap->a_flags, ap->a_offlo, ap->a_offhi);
}

static int
nb_specop_fsync(void *v)
{
	struct vop_fsync_args *ap = v;
	int error;

	error = nb_fsync(ap->a_vp, ap->a_flags, 0, 0);
	return error != 0 ? error : spec_fsync(v);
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
	struct vnode *vp = ap->a_vp;
	struct nb_attr a;

	nb_inode_attr(VTONB(vp)->ip, &a);
	/* Do not write what nobody can read. */
	if (a.nlink == 0 && vp->v_type == VREG)
		nb_pages_drop(vp);
	*ap->a_recycle = a.nlink == 0 || xport_inode_dontcache(VTONB(vp)->ip);
	return 0;
}

/*
 * XFS may still be at work on the vnode, which detach waits for.  A page fault
 * looks at v_data with vmobjlock held.  An interrupt that has let go of the last
 * pages may not have let go of the vnode yet.
 */
static int
nb_vop_reclaim(void *v)
{
	struct vop_reclaim_v2_args *ap = v;
	struct vnode *vp = ap->a_vp;
	struct nb_node *n = VTONB(vp);

	VOP_UNLOCK(vp);
	xport_inode_detach(n->ip);
	nb_output_wait(vp);
	nb_writer_forget(n);
	genfs_node_destroy(vp);
	rw_enter(vp->v_uobj.vmobjlock, RW_WRITER);
	vp->v_data = NULL;
	rw_exit(vp->v_uobj.vmobjlock);

	while (n->nwriters > 0) {
		n->nwriters--;
		xport_inode_close_write(n->ip);
	}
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
	{ &vop_getacl_desc,		nb_vop_getacl },		\
	{ &vop_setacl_desc,		nb_vop_setacl },		\
	{ &vop_aclcheck_desc,		nb_vop_aclcheck },		\
	{ &vop_fcntl_desc,		genfs_fcntl },			\
	{ &vop_inactive_desc,		nb_vop_inactive },		\
	{ &vop_reclaim_desc,		nb_vop_reclaim },		\
	{ &vop_lock_desc,		genfs_lock },			\
	{ &vop_unlock_desc,		genfs_unlock },			\
	{ &vop_islocked_desc,		genfs_islocked },		\
	{ &vop_print_desc,		nb_vop_print },			\
	{ &vop_bwrite_desc,		vn_bwrite },			\
	{ &vop_getextattr_desc,		nb_vop_getextattr },		\
	{ &vop_setextattr_desc,		nb_vop_setextattr },		\
	{ &vop_deleteextattr_desc,	nb_vop_deleteextattr },		\
	{ &vop_listextattr_desc,	nb_vop_listextattr }

int (**nb_vnodeop_p)(void *);
static const struct vnodeopv_entry_desc nb_vnodeop_entries[] = {
	NB_COMMON_ENTRIES,
	{ &vop_parsepath_desc,		genfs_parsepath },
	{ &vop_lookup_desc,		nb_vop_lookup },
	{ &vop_readdir_desc,		nb_vop_readdir },
	{ &vop_readlink_desc,		nb_vop_readlink },
	{ &vop_abortop_desc,		genfs_abortop },
	{ &vop_open_desc,		nb_vop_open },
	{ &vop_close_desc,		nb_vop_close },
	{ &vop_read_desc,		nb_vop_read },
	{ &vop_write_desc,		nb_vop_write },
	{ &vop_fallocate_desc,		nb_vop_fallocate },
	{ &vop_fdiscard_desc,		nb_vop_fdiscard },
	{ &vop_bmap_desc,		nb_vop_bmap },
	{ &vop_getpages_desc,		nb_vop_getpages },
	{ &vop_putpages_desc,		nb_vop_putpages },
	{ &vop_mmap_desc,		genfs_mmap },
	{ &vop_seek_desc,		genfs_seek },
	{ &vop_poll_desc,		genfs_poll },
	{ &vop_kqfilter_desc,		genfs_kqfilter },
	{ &vop_ioctl_desc,		genfs_enoioctl },
	{ &vop_revoke_desc,		genfs_revoke },
	{ &vop_fsync_desc,		nb_vop_fsync },
	{ &vop_pathconf_desc,		nb_vop_pathconf },
	{ &vop_advlock_desc,		nb_vop_advlock },
	{ &vop_create_desc,		nb_vop_create },
	{ &vop_mknod_desc,		nb_vop_mknod },
	{ &vop_mkdir_desc,		nb_vop_mkdir },
	{ &vop_symlink_desc,		nb_vop_symlink },
	{ &vop_link_desc,		nb_vop_link },
	{ &vop_remove_desc,		nb_vop_remove },
	{ &vop_rmdir_desc,		nb_vop_rmdir },
	{ &vop_rename_desc,		nb_vop_rename },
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
	{ &vop_fsync_desc,		nb_specop_fsync },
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
	{ &vop_fsync_desc,		nb_vop_fsync },
	{ &vop_strategy_desc,		vn_fifo_bypass },
	{ NULL, NULL }
};
const struct vnodeopv_desc nb_fifoop_opv_desc = {
	&nb_fifoop_p, nb_fifoop_entries
};
