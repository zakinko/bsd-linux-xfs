/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The caller's identity, and all files of a mount.  nb_pages.c has their data.
 */

#include <sys/cdefs.h>

#include "nb_pages.h"

#include <sys/fstrans.h>
#include <sys/kauth.h>

/*
 * Files
 */

/* v_interlock is held. */
static bool
nb_sync_selector(void *arg, struct vnode *vp)
{

	KASSERT(mutex_owned(vp->v_interlock));
	return vp->v_type == VREG && VTONB(vp) != NULL &&
	    os_vn_dirty((struct os_vnode *)vp);
}

/* An error stays with the file: whoever calls fsync(2) wants to know it. */
static int
nb_sync_file(struct vnode *vp)
{
	const int before = VTONB(vp)->error;
	int error;

	error = nb_putpages(vp, 0, 0, PGO_CLEANIT | PGO_SYNCIO);
	return error == 0 && before == 0 ? VTONB(vp)->error : error;
}

/*
 * XFS calls this with a file locked, when it is out of space, so no vnode lock
 * can be waited for.  Often this is a thread of XFS that fstrans knows nothing
 * about, while the one that ran out of space waits for it.  A suspension that
 * begins now waits for the latter, and still lets a lazy transaction in.
 */
int
os_mount_sync_data(struct os_mount *m)
{
	struct vnode_iterator *it;
	struct vnode *vp;
	int error = 0, verror;

	fstrans_start_lazy(m->mp);
	vfs_vnode_iterator_init(m->mp, &it);
	while ((vp = vfs_vnode_iterator_next(it, nb_sync_selector,
	    NULL)) != NULL) {
		verror = nb_sync_file(vp);
		if (error == 0)
			error = verror;
		vrele_async(vp);
	}
	vfs_vnode_iterator_destroy(it);
	fstrans_done(m->mp);
	return error;
}

/*
 * The caller.  A file server acts for others: what it is told of them is in
 * the arguments of a vnode operation, and is kept with the thread meanwhile.
 */
kauth_cred_t
nb_cred_enter(kauth_cred_t cred)
{
	kauth_cred_t *p = nb_thread_cred(), old = *p;

	*p = cred;
	return old;
}

void
nb_cred_exit(kauth_cred_t old)
{

	*nb_thread_cred() = old;
}

static kauth_cred_t
nb_cred(void)
{
	kauth_cred_t cred = *nb_thread_cred();

	return cred != NULL ? cred : kauth_cred_get();
}

uint32_t
os_cred_uid(void)
{

	return kauth_cred_geteuid(nb_cred());
}

uint32_t
os_cred_gid(void)
{

	return kauth_cred_getegid(nb_cred());
}

bool
os_cred_in_group(uint32_t gid)
{
	const kauth_cred_t cred = nb_cred();
	int member = 0;

	if (gid == kauth_cred_getegid(cred))
		return true;
	return kauth_cred_ismember_gid(cred, gid, &member) == 0 && member != 0;
}

/*
 * Reserved space has an action of its own, which FFS uses as well.  For the
 * others kauth wants to know the vnode, so the vnode operations ask it, and
 * what is left here is whether this is the superuser.
 */
bool
os_cred_has(enum os_priv p)
{
	const kauth_cred_t cred = nb_cred();

	if (p == OS_PRIV_RESOURCE)
		return kauth_authorize_system(cred,
		    KAUTH_SYSTEM_FS_RESERVEDSPACE, 0, NULL, NULL, NULL) == 0;
	return kauth_authorize_generic(cred, KAUTH_GENERIC_ISSUSER, NULL) == 0;
}
