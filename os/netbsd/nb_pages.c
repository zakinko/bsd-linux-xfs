/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Cached data, and what XFS asks to be done with it; see port/os_vfs.h.
 */

#include <sys/cdefs.h>

#include "nb_pages.h"

#include <sys/kmem.h>

#define NB_WRITE_BEHIND	(1024 * 1024)	/* start to write after that much */

/*
 * Pages that are busy
 */

/* Gives n more pages, which follow the ones there are. */
static int
nb_window_add(struct nb_window *w, unsigned int n, int flags)
{
	struct vnode *vp = w->vp;
	int count = n;
	struct vop_getpages_args ap = {
		.a_desc		= VDESC(vop_getpages),
		.a_vp		= vp,
		.a_offset	= w->start + ptoa((off_t)w->n),
		.a_m		= &w->pg[w->n],
		.a_count	= &count,
		.a_centeridx	= 0,
		.a_access_type	= VM_PROT_READ | VM_PROT_WRITE,
		.a_advice	= UVM_ADV_NORMAL,
		.a_flags	= PGO_SYNCIO | PGO_NOBLOCKALLOC |
		    PGO_NOTIMESTAMP | PGO_PASTEOF | flags
	};
	int error;

	if (n == 0)
		return 0;
	KASSERT(w->n + n <= NB_CLUSTER_MAX);
	rw_enter(vp->v_uobj.vmobjlock, RW_WRITER);
	error = genfs_getpages(&ap);
	if (error == 0)
		w->n += n;
	return error;
}

/* Nobody has written to them after all.  What was not read is no good. */
static void
nb_window_drop(struct nb_window *w)
{
	krwlock_t *lock = w->vp->v_uobj.vmobjlock;
	unsigned int i;

	if (w->n == 0)
		return;
	rw_enter(lock, RW_WRITER);
	for (i = 0; i < w->n; i++) {
		if ((w->pg[i]->flags & PG_FAKE) != 0)
			w->pg[i]->flags |= PG_RELEASED;
		else {
			pmap_page_protect(w->pg[i], NB_PROT_READ);
			w->pg[i]->flags |= PG_RDONLY;
		}
	}
	uvm_page_unbusy(w->pg, w->n);
	rw_exit(lock);
	w->n = 0;
}

/*
 * Pages lent to the network, for one, keep the contents they had.  As in
 * ubc_fault_page(), but we can wait for memory.
 */
static void
nb_window_unloan(struct nb_window *w)
{
	krwlock_t *lock = w->vp->v_uobj.vmobjlock;
	struct vm_page *pg;
	unsigned int i = 0;

	rw_enter(lock, RW_WRITER);
	while (i < w->n) {
		if (w->pg[i]->loan_count == 0) {
			i++;
			continue;
		}
		pg = uvm_loanbreak(w->pg[i]);
		if (pg == NULL) {
			rw_exit(lock);
			nb_memory_wait();
			rw_enter(lock, RW_WRITER);
			continue;
		}
		/* It is born dirty, which the vnode has not heard of. */
		uvm_pagemarkdirty(pg, UVM_PAGE_STATUS_CLEAN);
		uvm_pagemarkdirty(pg, UVM_PAGE_STATUS_DIRTY);
		w->pg[i++] = pg;
	}
	rw_exit(lock);
}

/*
 * The pages for bytes start to end, and those around them if a block is
 * larger.  With overwrite the caller will fill in all of the range, so that
 * only pages at its ends have to be read; the others may be PG_FAKE.  The
 * lowest page comes first, or two threads could wait for each other.
 */
static int
nb_window_fill(struct nb_window *w, off_t start, off_t end, off_t hi,
    bool overwrite)
{
	const off_t lo = w->start;
	off_t fstart = hi, fend = hi;
	int error;

	if (overwrite) {
		fstart = round_page(start);
		fend = end >= w->vp->v_size ? round_page(end) :
		    trunc_page(end);
	}
	if (lo == fstart && hi == fend)
		return nb_window_add(w, atop(hi - lo), PGO_OVERWRITE);
	/* With large blocks genfs may want pages before these once more. */
	if (fstart >= fend || nb_unit(w->vp) != PAGE_SIZE)
		return nb_window_add(w, atop(hi - lo), 0);

	error = nb_window_add(w, atop(fstart - lo), 0);
	if (error == 0)
		error = nb_window_add(w, atop(fend - fstart), PGO_OVERWRITE);
	if (error == 0)
		error = nb_window_add(w, atop(hi - fend), 0);
	return error;
}

int
nb_window_get(struct nb_window *w, struct vnode *vp, off_t start, off_t end,
    bool overwrite)
{
	const off_t unit = nb_unit(vp);
	const off_t hi = MIN(roundup2(end, unit),
	    round_page(MAX(vp->v_size, end)));
	int error;

	w->vp = vp;
	w->start = rounddown2(start, unit);
	w->n = 0;
	KASSERT(start < end);
	KASSERT(hi - w->start <= nb_span(vp));

	error = nb_window_fill(w, start, end, hi, overwrite);
#ifdef DEBUG
	if (error)
		printf("xfs: inode %ju: no pages for %jd to %jd of %jd: %d\n",
		    (uintmax_t)VTONB(vp)->ino, (intmax_t)start, (intmax_t)end,
		    (intmax_t)vp->v_size, error);
#endif
	if (error)
		nb_window_drop(w);
	else
		nb_window_unloan(w);
	return error;
}

/* writable: all of it has space, so processes may write to it. */
void
nb_window_dirty(struct nb_window *w, bool writable)
{
	krwlock_t *lock = w->vp->v_uobj.vmobjlock;
	struct vm_page *pg;
	unsigned int i;

	rw_enter(lock, RW_WRITER);
	for (i = 0; i < w->n; i++) {
		pg = w->pg[i];
		pg->flags &= ~PG_FAKE;
		if (writable)
			pg->flags &= ~PG_RDONLY;
		else {
			pmap_page_protect(pg, NB_PROT_READ);
			pg->flags |= PG_RDONLY;
		}
		uvm_pagemarkdirty(pg, UVM_PAGE_STATUS_DIRTY);
		uvm_pagelock(pg);
		uvm_pageactivate(pg);
		uvm_pageunlock(pg);
	}
	rw_exit(lock);
}

void
nb_window_put(struct nb_window *w)
{
	krwlock_t *lock = w->vp->v_uobj.vmobjlock;

	rw_enter(lock, RW_WRITER);
	uvm_page_unbusy(w->pg, w->n);
	rw_exit(lock);
}

/*
 * The page at that offset if there is one, not busy.  vmobjlock is held, and
 * let go of in between if it was busy.
 */
struct vm_page *
nb_page_unbusy_lookup(struct vnode *vp, off_t off)
{
	krwlock_t *lock = vp->v_uobj.vmobjlock;
	struct vm_page *pg;

	KASSERT(rw_write_held(lock));
	while ((pg = uvm_pagelookup(&vp->v_uobj, off)) != NULL &&
	    (pg->flags & PG_BUSY) != 0) {
		uvm_pagewait(pg, lock, "xfspage");
		rw_enter(lock, RW_WRITER);
	}
	return pg;
}

/*
 * The size of the file
 */

/*
 * Pages past the end are only there while somebody writes to them, or if XFS
 * had them cleared to make the file longer.
 */
static void
nb_writesize_raise(struct vnode *vp, off_t size)
{

	if (size > vp->v_writesize)
		uvm_vnp_setwritesize(vp, size);
}

/*
 * When a process was allowed to write to the last page, space was only
 * reserved up to the end of the file.  It has to ask again for the rest.
 */
static void
nb_eof_protect(struct vnode *vp, off_t size)
{
	krwlock_t *lock = vp->v_uobj.vmobjlock;
	struct vm_page *pg;

	if ((size & PAGE_MASK) == 0 ||
	    vp->v_mount->mnt_fs_bshift >= PAGE_SHIFT)
		return;
	rw_enter(lock, RW_WRITER);
	pg = nb_page_unbusy_lookup(vp, trunc_page(size));
	if (pg != NULL) {
		pmap_page_protect(pg, NB_PROT_READ);
		pg->flags |= PG_RDONLY;
	}
	rw_exit(lock);
}

static void
nb_size_set(struct vnode *vp, int64_t size)
{

	size = nb_file_vsize(vp->v_mount, size);
	if (size > vp->v_size)
		uvm_vnp_setwritesize(vp, size);
	uvm_vnp_setsize(vp, size);
}

void
os_vn_setsize(struct os_vnode *vn, int64_t size)
{
	struct vnode *vp = nb_vnode(vn);
	const off_t old = vp->v_size;

	nb_size_set(vp, size);
	if (size > old)
		nb_eof_protect(vp, old);
}

/*
 * Changing data
 */

/*
 * What is past the end of the file on the disk may be anything.  old is where
 * the end was, and start to end are the bytes that get new contents: from src,
 * or zeroes if that is NULL.
 */
static void
nb_window_copy(struct nb_window *w, off_t old, off_t start, off_t end,
    const char *src)
{
	const off_t lo = w->start, hi = lo + ptoa((off_t)w->n);
	const vaddr_t kva = uvm_pagermapin(w->pg, w->n,
	    UVMPAGER_MAPIN_READ | UVMPAGER_MAPIN_WAITOK);
	char *p = (char *)kva - lo;

	if (MAX(lo, old) < start)
		memset(p + MAX(lo, old), 0, start - MAX(lo, old));
	if (src != NULL)
		memcpy(p + start, src, end - start);
	else
		memset(p + start, 0, end - start);
	if (MAX(end, old) < hi)
		memset(p + MAX(end, old), 0, hi - MAX(end, old));
	uvm_pagermapout(kva, w->n);
}

/* No more than a window.  grow: the file is as long as this afterwards. */
static int
nb_store(struct vnode *vp, off_t start, off_t end, const char *src, bool grow)
{
	const off_t old = vp->v_size;
	struct nb_window w;
	int error;

	nb_writesize_raise(vp, end);
	error = nb_window_get(&w, vp, start, end, true);
	if (error)
		return error;
	nb_window_copy(&w, old, start, end, src);
	nb_window_dirty(&w, false);
	if (grow && end > old) {
		xport_size_raise(VTONB(vp)->ip, end);
		nb_size_set(vp, end);
	}
	nb_window_put(&w);
	if (grow && end > old && trunc_page(old) < w.start)
		nb_eof_protect(vp, old);
	return 0;
}

/* Where the window that has start in it ends. */
static off_t
nb_step(const struct vnode *vp, off_t start, off_t end)
{

	return MIN(end, rounddown2(start, nb_unit(vp)) + nb_span(vp));
}

/*
 * A program that writes faster than the disk must not fill the memory: pages
 * without blocks can only be written by threads that need memory themselves.
 */
static void
nb_write_behind(struct vnode *vp, off_t start, off_t end)
{
	const off_t behind = rounddown2(end, NB_WRITE_BEHIND);

	if (nb_memory_short()) {
		(void)nb_putpages(vp, trunc_page(start), round_page(end),
		    PGO_CLEANIT | PGO_SYNCIO);
		return;
	}
	if (rounddown2(start, NB_WRITE_BEHIND) == behind)
		return;
	(void)nb_putpages(vp, behind - NB_WRITE_BEHIND, behind,
	    PGO_CLEANIT);
}

/* Copies up to len bytes; a part of it if the rest is not there. */
static int
nb_write_step(struct vnode *vp, struct os_uio *u, off_t pos, size_t len,
    char *buf, size_t *done)
{
	const size_t before = u->uio->uio_resid;
	size_t n;
	int error, serror;

	/*
	 * The program's memory may be the very pages it is copied to, so it
	 * is touched before any of them is busy.
	 */
	error = uiomove(buf, len, u->uio);
	n = before - u->uio->uio_resid;
	if (n == 0)
		return error;
	serror = nb_store(vp, pos, pos + n, buf, true);
	if (serror)
		return serror;
	*done += n;
	nb_write_behind(vp, pos, pos + n);
	return error;
}

int
os_vn_write(struct os_vnode *vn, struct os_uio *u, int64_t pos, size_t len,
    size_t *done)
{
	struct vnode *vp = nb_vnode(vn);
	const size_t space = MIN(len, (size_t)nb_span(vp));
	off_t at, next;
	char *buf;

	*done = 0;
	if (u->error != 0)
		return u->error;
	buf = kmem_alloc(space, KM_SLEEP);
	while (u->error == 0 && *done < len) {
		at = pos + *done;
		next = nb_step(vp, at, MIN(at + (off_t)space,
		    pos + (off_t)len));
		u->error = nb_write_step(vp, u, at, next - at, buf, done);
	}
	kmem_free(buf, space);
	return u->error;
}

int
os_vn_zero(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct vnode *vp = nb_vnode(vn);
	off_t next;
	int error = 0;

	end = nb_file_vsize(vp->v_mount, end);
	for (; error == 0 && start < end; start = next) {
		next = nb_step(vp, start, end);
		error = nb_store(vp, start, next, NULL, false);
	}
	return error;
}

int
os_vn_redirty(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct vnode *vp = nb_vnode(vn);
	struct nb_window w;
	off_t next;
	int error;

	end = MIN(end, vp->v_size);
	for (; start < end; start = next) {
		next = nb_step(vp, start, end);
		error = nb_window_get(&w, vp, start, next, false);
		if (error)
			return error;
		nb_window_dirty(&w, false);
		nb_window_put(&w);
		nb_write_behind(vp, start, next);
	}
	return 0;
}

int
os_vn_read(struct os_vnode *vn, struct os_uio *u, int64_t pos, size_t len,
    size_t *done)
{
	struct vnode *vp = nb_vnode(vn);
	const size_t before = u->uio->uio_resid;
	size_t left = len;
	int error = 0;

	KASSERT(u->uio->uio_offset == pos);
	while (error == 0 && left > 0) {
		error = ubc_uiomove(&vp->v_uobj, u->uio, left, u->advice,
		    UBC_READ | UBC_PARTIALOK | UBC_VNODE_FLAGS(vp));
		left = len - (before - u->uio->uio_resid);
	}
	*done = len - left;
	return error;
}

/*
 * Throwing data away
 */

/* Clears a part of a page if it is there.  Dirty or not, it stays so. */
static void
nb_page_clear(struct vnode *vp, off_t start, off_t end)
{
	krwlock_t *lock = vp->v_uobj.vmobjlock;
	struct vm_page *pg;
	vaddr_t kva;

	KASSERT(trunc_page(start) == trunc_page(end - 1));
	rw_enter(lock, RW_WRITER);
	pg = nb_page_unbusy_lookup(vp, trunc_page(start));
	if (pg == NULL) {
		rw_exit(lock);
		return;
	}
	pmap_page_protect(pg, NB_PROT_READ);
	pg->flags |= PG_BUSY | PG_RDONLY;
	UVM_PAGE_OWN(pg, "nb_page_clear");
	rw_exit(lock);

	kva = uvm_pagermapin(&pg, 1,
	    UVMPAGER_MAPIN_READ | UVMPAGER_MAPIN_WAITOK);
	memset((char *)kva + (start & PAGE_MASK), 0, end - start);
	uvm_pagermapout(kva, 1);

	rw_enter(lock, RW_WRITER);
	uvm_page_unbusy(&pg, 1);
	rw_exit(lock);
}

void
os_vn_discard(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct vnode *vp = nb_vnode(vn);
	const off_t limit = nb_file_vsize(vp->v_mount, INT64_MAX);
	off_t first, last;

	end = MIN(end, limit);
	if (start >= end)
		return;
	first = round_page(start);
	last = end == limit ? 0 : trunc_page(end);
	if (first != start)
		nb_page_clear(vp, start, MIN(first, end));
	if (last == 0 || first < last)
		(void)nb_putpages(vp, first, last, PGO_FREE | PGO_SYNCIO);
	if (last >= first && last != 0 && last != end)
		nb_page_clear(vp, last, end);
}

/* All of a file that nobody will read again. */
void
nb_pages_drop(struct vnode *vp)
{

	(void)nb_putpages(vp, 0, 0, PGO_FREE | PGO_SYNCIO);
}

int
os_vn_invalidate(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct vnode *vp = nb_vnode(vn);
	int64_t dstart, dend;
	int error = 0;
	off_t last;

	if (start >= end)
		return 0;
	last = nb_page_end(vp, end);
	start = trunc_page(start);
	for (;;) {
		dstart = start;
		dend = end;
		if (!os_vn_next_dirty(vn, &dstart, &dend))
			break;
		error = EBUSY;
		if (start < dstart)
			(void)nb_putpages(vp, start, dstart,
			    PGO_FREE | PGO_SYNCIO);
		start = dend;
	}
	if (last == 0 || start < last)
		(void)nb_putpages(vp, start, last, PGO_FREE | PGO_SYNCIO);
	return error;
}

/*
 * What is dirty
 */

/* Where the dirty pages from pg on end. */
static off_t
nb_dirty_end(struct uvm_page_array *a, struct vm_page *pg, off_t end)
{
	off_t next = pg->offset;

	while (pg != NULL && pg->offset == next && next < end) {
		next += PAGE_SIZE;
		uvm_page_array_advance(a);
		pg = uvm_page_array_fill_and_peek(a, next, 0);
	}
	return next;
}

/* A page that is being written is clean already, but has a tag as well. */
bool
os_vn_next_dirty(struct os_vnode *vn, int64_t *start, int64_t *end)
{
	struct uvm_object *uobj = &nb_vnode(vn)->v_uobj;
	struct uvm_page_array a;
	struct vm_page *pg;
	bool found;

	if (*start >= *end)
		return false;
	uvm_page_array_init(&a, uobj,
	    UVM_PAGE_ARRAY_FILL_DIRTY | UVM_PAGE_ARRAY_FILL_WRITEBACK);
	rw_enter(uobj->vmobjlock, RW_READER);
	pg = uvm_page_array_fill_and_peek(&a, trunc_page(*start), 0);
	found = pg != NULL && pg->offset < *end;
	if (found) {
		*start = pg->offset;
		*end = nb_dirty_end(&a, pg, *end);
	}
	rw_exit(uobj->vmobjlock);
	uvm_page_array_fini(&a);
	return found;
}

bool
os_vn_dirty(struct os_vnode *vn)
{
	struct vnode *vp = nb_vnode(vn);

	return atomic_load_relaxed(&vp->v_numoutput) != 0 ||
	    (atomic_load_relaxed(&vp->v_iflag) & VI_ONWORKLST) != 0;
}

int
os_vn_sync(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct vnode *vp = nb_vnode(vn);
	int error = 0, werror;

	/* XFS may well ask for nothing, but wants to hear of old errors. */
	if (start < end)
		error = nb_putpages(vp, trunc_page(start),
		    nb_page_end(vp, end), PGO_CLEANIT | PGO_SYNCIO);
	werror = nb_error_take(vp);
	return error != 0 ? error : werror;
}

void
os_vn_flush(struct os_vnode *vn)
{

	nb_writer_queue(nb_vnode(vn));
}
