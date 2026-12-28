/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Objects for files; see vnode.h.
 */

#include <stdlib.h>

#include "vnode.h"

void
mnt_init(struct os_mount *m)
{

	memset(m, 0, sizeof(*m));
	os_spin_init(&m->lock, "mount");
	os_cv_init(&m->cv, "mount");
	m->pagesize = PAGE_SIZE;
	m->maxpages = 4096;
}

static void
start_thread(os_thread_t *t, void (*fn)(void *), struct os_mount *m,
    const char *name)
{
	int error = os_thread_create(t, fn, m, name);

	if (error != 0)
		os_panic("no thread for %s: %s", name, strerror(error));
}

void
mnt_start(struct os_mount *m, struct super_block *sb)
{

	if (sb->s_blocksize > m->pagesize)
		m->pagesize = sb->s_blocksize;
	m->running = true;
	start_thread(&m->flusher, cache_flusher, m, "flusher");
	start_thread(&m->pager, cache_pager, m, "pager");
}

void
mnt_stop(struct os_mount *m)
{

	mnt_forget(m);
	if (m->running) {
		os_spin_enter(&m->lock);
		m->stop = true;
		os_cv_broadcast(&m->cv);
		os_spin_exit(&m->lock);
		os_thread_join(&m->flusher);
		os_thread_join(&m->pager);
	}
	/* The flusher may have been the last to use one. */
	mnt_forget(m);
	if (m->vnodes != NULL || m->npages != 0)
		os_panic("files in use at unmount");
}

/*
 * Find the object of an inode, with the lock held.  One that is about to go
 * has to be waited for: the inode cannot have two.
 */
static struct os_vnode *
vn_find(struct os_mount *m, const struct inode *ip)
{
	struct os_vnode *vn;

again:
	for (vn = m->vnodes; vn != NULL && vn->ip != ip; vn = vn->next)
		;
	if (vn != NULL && vn->dying) {
		os_cv_wait(&m->cv, &m->lock);
		goto again;
	}
	return vn;
}

static void
vn_ref_locked(struct os_vnode *vn)
{

	if (vn->refs++ == 0)
		vn->mnt->nunused--;
}

void
vn_ref(struct os_vnode *vn)
{

	os_spin_enter(&vn->mnt->lock);
	vn_ref_locked(vn);
	os_spin_exit(&vn->mnt->lock);
}

int
vn_get(struct os_mount *m, struct inode *ip, struct os_vnode **vnp)
{
	struct os_vnode *vn, *new = os_alloc(sizeof(*new), OS_M_ZERO);
	int error = 0;

	if (new == NULL) {
		iput(ip);
		return ENOMEM;
	}
	os_spin_enter(&m->lock);
	vn = vn_find(m, ip);
	if (vn != NULL) {
		vn_ref_locked(vn);
	} else {
		new->mnt = m;
		new->ip = ip;
		new->refs = 1;
		error = xport_inode_attach(ip, new);
		if (error == 0) {
			new->next = m->vnodes;
			m->vnodes = new;
		}
	}
	os_spin_exit(&m->lock);
	if (vn != NULL || error != 0) {
		os_free(new, sizeof(*new));
		iput(ip);
	}
	*vnp = vn != NULL ? vn : new;
	return error;
}

static void
vn_unlink(struct os_mount *m, struct os_vnode *vn)
{
	struct os_vnode **p = &m->vnodes;

	while (*p != vn)
		p = &(*p)->next;
	*p = vn->next;
}

/* It is dying, and nobody uses it. */
static void
vn_destroy(struct os_vnode *vn)
{
	struct os_mount *m = vn->mnt;
	int error;

	if (vn->ip->i_nlink != 0) {
		error = os_vn_sync(vn, 0, OS_VN_EOF);
		if (error != 0)
			fprintf(stderr, "inode %ju: data lost: %s\n",
			    (uintmax_t)vn->ip->i_ino, strerror(error));
	}
	os_vn_discard(vn, 0, OS_VN_EOF);
	xport_inode_detach(vn->ip);

	os_spin_enter(&m->lock);
	vn_unlink(m, vn);
	os_cv_broadcast(&m->cv);
	os_spin_exit(&m->lock);
	iput(vn->ip);
	os_free(vn, sizeof(*vn));
}

static bool
vn_unwanted(const struct os_vnode *vn)
{

	return vn->mnt->nunused > vn->mnt->maxunused ||
	    vn->ip->i_nlink == 0 || xport_inode_dontcache(vn->ip);
}

void
vn_put(struct os_vnode *vn)
{
	struct os_mount *m = vn->mnt;
	bool last = false;

	os_spin_enter(&m->lock);
	if (--vn->refs == 0) {
		m->nunused++;
		last = vn_unwanted(vn);
	}
	if (last) {
		m->nunused--;
		vn->dying = true;
	}
	os_spin_exit(&m->lock);
	if (last)
		vn_destroy(vn);
}

void
mnt_forget(struct os_mount *m)
{
	struct os_vnode *vn;

	for (;;) {
		os_spin_enter(&m->lock);
		for (vn = m->vnodes; vn != NULL; vn = vn->next)
			if (vn->refs == 0 && !vn->dying)
				break;
		if (vn != NULL) {
			m->nunused--;
			vn->dying = true;
		}
		os_spin_exit(&m->lock);
		if (vn == NULL)
			return;
		vn_destroy(vn);
	}
}

/*
 * The next object after vn, or the first.  Takes a reference to it and gives
 * up that to vn.  Waits for those that are going, as their data is being
 * written.
 */
static struct os_vnode *
vn_next(struct os_mount *m, struct os_vnode *vn)
{
	struct os_vnode *next;

	os_spin_enter(&m->lock);
again:
	next = vn != NULL ? vn->next : m->vnodes;
	if (next != NULL && next->dying) {
		os_cv_wait(&m->cv, &m->lock);
		goto again;
	}
	if (next != NULL)
		vn_ref_locked(next);
	os_spin_exit(&m->lock);
	if (vn != NULL)
		vn_put(vn);
	return next;
}

int
os_mount_sync_data(struct os_mount *m)
{
	struct os_vnode *vn = NULL;
	int error, first = 0;

	while ((vn = vn_next(m, vn)) != NULL) {
		error = os_vn_sync(vn, 0, OS_VN_EOF);
		if (first == 0)
			first = error;
	}
	return first;
}

int
vn_root(struct os_mount *m, struct super_block *sb, struct os_vnode **vnp)
{
	struct inode *ip = igrab(d_inode(sb->s_root));

	return ip == NULL ? EIO : vn_get(m, ip, vnp);
}

int
vn_lookup(struct os_vnode *dir, const char *name, size_t len,
    struct os_vnode **vnp)
{
	struct inode *ip;
	int error;

	error = xport_lookup(dir->ip, name, len, &ip);
	return error != 0 ? error : vn_get(dir->mnt, ip, vnp);
}
