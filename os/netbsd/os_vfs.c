/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The caller's identity, and cached data.
 *
 * All mounts are read-only for now, so no page is ever dirty and no file
 * changes its size; see NOTES.md for what it takes to have more.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/kauth.h>
#include <sys/vnode.h>

#include <uvm/uvm_extern.h>

/* What nb_vfsops.c gave to xport_inode_attach(). */
static inline struct vnode *
nb_vnode(struct os_vnode *vn)
{

	return (struct vnode *)vn;
}

int
os_vn_sync(struct os_vnode *vn, int64_t start, int64_t end)
{

	return 0;
}

void
os_vn_discard(struct os_vnode *vn, int64_t start, int64_t end)
{

	panic("%s: read-only file system", __func__);
}

int
os_vn_invalidate(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct vnode *vp = nb_vnode(vn);

	/* This unlocks it. */
	rw_enter(vp->v_uobj.vmobjlock, RW_WRITER);
	return VOP_PUTPAGES(vp, trunc_page(start),
	    end == OS_VN_EOF ? 0 : round_page(end),
	    PGO_CLEANIT | PGO_FREE | PGO_SYNCIO);
}

void
os_vn_setsize(struct os_vnode *vn, int64_t size)
{

	panic("%s: read-only file system", __func__);
}

int
os_vn_read(struct os_vnode *vn, struct os_uio *uio, int64_t pos, size_t len,
    size_t *done)
{

	/* nb_vnops.c reads through ubc_uiomove() and has no use for this. */
	panic("%s: not used", __func__);
}

int
os_vn_write(struct os_vnode *vn, struct os_uio *uio, int64_t pos, size_t len,
    size_t *done)
{

	panic("%s: read-only file system", __func__);
}

int
os_vn_zero(struct os_vnode *vn, int64_t start, int64_t end)
{

	panic("%s: read-only file system", __func__);
}

int
os_vn_redirty(struct os_vnode *vn, int64_t start, int64_t end)
{

	panic("%s: read-only file system", __func__);
}

bool
os_vn_next_dirty(struct os_vnode *vn, int64_t *start, int64_t *end)
{

	return false;
}

void
os_vn_flush(struct os_vnode *vn)
{
}

bool
os_vn_dirty(struct os_vnode *vn)
{

	return false;
}

int
os_mount_sync_data(struct os_mount *m)
{

	return 0;
}

uint32_t
os_cred_uid(void)
{

	return kauth_cred_geteuid(kauth_cred_get());
}

uint32_t
os_cred_gid(void)
{

	return kauth_cred_getegid(kauth_cred_get());
}

bool
os_cred_in_group(uint32_t gid)
{
	const kauth_cred_t cred = kauth_cred_get();
	int member = 0;

	if (gid == kauth_cred_getegid(cred))
		return true;
	return kauth_cred_ismember_gid(cred, gid, &member) == 0 && member != 0;
}

/*
 * Reserved space has an action of its own, which FFS uses as well.  For the
 * others kauth wants to know the vnode, so the vnode operations will have to
 * ask it, and what is left here is whether this is the superuser.
 */
bool
os_cred_has(enum os_priv p)
{
	const kauth_cred_t cred = kauth_cred_get();

	if (p == OS_PRIV_RESOURCE)
		return kauth_authorize_system(cred,
		    KAUTH_SYSTEM_FS_RESERVEDSPACE, 0, NULL, NULL, NULL) == 0;
	return kauth_authorize_generic(cred, KAUTH_GENERIC_ISSUSER, NULL) == 0;
}
