/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Cached data; see vnode.h, and os_vfs.h for what the functions os_vn_* have
 * to do.
 */

#include <linux/bio.h>
#include <linux/minmax.h>

#include "os_user.h"
#include "vnode.h"

#define BATCH		16
#define FLUSH_EVERY	200000000	/* nanoseconds */

/*
 * The list of all pages by their last use.  The lock is held.
 */
static void
use_remove(struct os_mount *m, struct page *p)
{

	*(p->older != NULL ? &p->older->newer : &m->oldest) = p->newer;
	*(p->newer != NULL ? &p->newer->older : &m->newest) = p->older;
}

static void
use_insert(struct os_mount *m, struct page *p)
{

	p->newer = NULL;
	p->older = m->newest;
	*(p->older != NULL ? &p->older->newer : &m->oldest) = p;
	m->newest = p;
}

/*
 * The pages of a file.  The lock is held.
 */

/* The first that ends after pos. */
static struct page *
page_after(struct os_vnode *vn, int64_t pos)
{
	int64_t size = vn->mnt->pagesize;
	struct page *p = vn->last, *found = NULL;

	/* pos may be next to INT64_MAX. */
	while (p != NULL && p->pos > pos - size) {
		found = p;
		p = p->prev;
	}
	return found;
}

static struct page *
page_find(struct os_vnode *vn, int64_t pos)
{
	struct page *p = page_after(vn, pos);

	return p != NULL && p->pos == pos ? p : NULL;
}

static void
page_insert(struct os_vnode *vn, struct page *p)
{
	struct os_mount *m = vn->mnt;

	p->next = page_after(vn, p->pos);
	p->prev = p->next != NULL ? p->next->prev : vn->last;
	*(p->prev != NULL ? &p->prev->next : &vn->first) = p;
	*(p->next != NULL ? &p->next->prev : &vn->last) = p;
	use_insert(m, p);
	if (++m->npages > m->maxpages)
		os_cv_broadcast(&m->cv);	/* for the pager */
}

/* Nobody else can have it: it is not busy and not being written. */
static void
page_remove(struct page *p)
{
	struct os_vnode *vn = p->vn;
	struct os_mount *m = vn->mnt;

	*(p->prev != NULL ? &p->prev->next : &vn->first) = p->next;
	*(p->next != NULL ? &p->next->prev : &vn->last) = p->prev;
	use_remove(m, p);
	m->npages--;
	os_free(p->data, m->pagesize);
	os_free(p, sizeof(*p));
	os_cv_broadcast(&m->cv);
}

static struct page *
page_alloc(struct os_vnode *vn, int64_t pos)
{
	struct page *p = os_alloc(sizeof(*p), OS_M_ZERO | OS_M_NOFS);

	if (p == NULL)
		return NULL;
	p->data = os_alloc(vn->mnt->pagesize, OS_M_NOFS);
	if (p->data == NULL) {
		os_free(p, sizeof(*p));
		return NULL;
	}
	p->vn = vn;
	p->pos = pos;
	p->busy = true;
	return p;
}

/*
 * Get the page at pos busy.  If it is not there, it is made.  To change it,
 * wait until it is not being written.  The lock is held; it is released
 * meanwhile.
 */
static struct page *
page_enter(struct os_vnode *vn, int64_t pos, bool change)
{
	struct os_mount *m = vn->mnt;
	struct page *p, *new = NULL;

	for (;;) {
		p = page_find(vn, pos);
		if (p != NULL && !p->busy && !(change && p->writing))
			break;
		if (p != NULL) {
			os_cv_wait(&m->cv, &m->lock);
			continue;
		}
		if (new != NULL) {
			page_insert(vn, new);
			return new;
		}
		os_spin_exit(&m->lock);
		new = page_alloc(vn, pos);
		os_spin_enter(&m->lock);
		if (new == NULL)
			return NULL;
	}
	if (new != NULL) {
		os_free(new->data, m->pagesize);
		os_free(new, sizeof(*new));
	}
	p->busy = true;
	return p;
}

static void
page_exit(struct page *p)
{
	struct os_mount *m = p->vn->mnt;

	p->busy = false;
	use_remove(m, p);
	use_insert(m, p);
	os_cv_broadcast(&m->cv);
}

/*
 * Read a page that is busy and has no data yet.  The lock is not held.  What
 * is past the end of the file is zero, whatever the disk has.
 */
static int
page_fill(struct page *p)
{
	struct inode *ip = p->vn->ip;
	size_t size = p->vn->mnt->pagesize, off, n;
	int64_t eof = i_size_read(ip);
	struct iomap map;
	int error;

	memset(p->data, 0, size);
	for (off = 0; off < size && p->pos + (int64_t)off < eof; off += n) {
		error = xport_read_map(ip, p->pos + off, size - off, &map);
		if (error != 0)
			return error;
		n = min_t(uint64_t, size - off,
		    map.offset + map.length - (p->pos + off));
		if (map.type != IOMAP_MAPPED)
			continue;
		error = bdev_rw_virt(map.bdev,
		    (map.addr + (p->pos + off - map.offset)) >> 9,
		    p->data + off, n, REQ_OP_READ);
		if (error != 0)
			return -error;
	}
	if (p->pos + (int64_t)size > eof) {
		off = eof > p->pos ? eof - p->pos : 0;
		memset(p->data + off, 0, size - off);
	}
	return 0;
}

/* The same as page_enter, with data.  Neither is called with the lock. */
static int
page_get(struct os_vnode *vn, int64_t pos, bool change, struct page **pp)
{
	struct os_mount *m = vn->mnt;
	struct page *p;
	int error = 0;

	os_spin_enter(&m->lock);
	p = page_enter(vn, pos, change);
	os_spin_exit(&m->lock);
	if (p == NULL)
		return ENOMEM;
	if (!p->valid)
		error = page_fill(p);
	if (error == 0) {
		p->valid = true;
		*pp = p;
		return 0;
	}
	os_spin_enter(&m->lock);
	page_exit(p);
	os_spin_exit(&m->lock);
	return error;
}

static void
page_put(struct page *p, bool dirty)
{
	struct os_mount *m = p->vn->mnt;

	os_spin_enter(&m->lock);
	p->dirty |= dirty;
	page_exit(p);
	os_spin_exit(&m->lock);
}

/*
 * Copy or clear, page by page
 */
int
os_vn_read(struct os_vnode *vn, struct os_uio *uio, int64_t pos, size_t len,
    size_t *done)
{
	size_t size = vn->mnt->pagesize, off, n;
	struct page *p;
	int error;

	for (*done = 0; *done < len; *done += n) {
		off = (pos + *done) & (size - 1);
		n = min3(size - off, len - *done, uio->left);
		if (n == 0)
			return EFAULT;
		error = page_get(vn, pos + *done - off, false, &p);
		if (error != 0)
			return error;
		memcpy(uio->base, p->data + off, n);
		page_put(p, false);
		uio->base += n;
		uio->left -= n;
	}
	return 0;
}

int
os_vn_write(struct os_vnode *vn, struct os_uio *uio, int64_t pos, size_t len,
    size_t *done)
{
	size_t size = vn->mnt->pagesize, off, n;
	struct page *p;
	int error;

	for (*done = 0; *done < len; *done += n) {
		off = (pos + *done) & (size - 1);
		n = min3(size - off, len - *done, uio->left);
		if (n == 0)
			return EFAULT;
		error = page_get(vn, pos + *done - off, true, &p);
		if (error != 0)
			return error;
		memcpy(p->data + off, uio->base, n);
		xport_size_raise(vn->ip, pos + *done + n);
		page_put(p, true);
		uio->base += n;
		uio->left -= n;
	}
	return 0;
}

static int
change_range(struct os_vnode *vn, int64_t start, int64_t end, bool clear)
{
	size_t size = vn->mnt->pagesize, off, n;
	struct page *p;
	int error;

	for (; start < end; start += n) {
		off = start & (size - 1);
		n = min_t(uint64_t, size - off, end - start);
		error = page_get(vn, start - off, true, &p);
		if (error != 0)
			return error;
		if (clear)
			memset(p->data + off, 0, n);
		page_put(p, true);
	}
	return 0;
}

int
os_vn_zero(struct os_vnode *vn, int64_t start, int64_t end)
{

	return change_range(vn, start, end, true);
}

int
os_vn_redirty(struct os_vnode *vn, int64_t start, int64_t end)
{

	return change_range(vn, start, end, false);
}

/*
 * Throw data away
 */

/* All pages that end after start and begin before end, with the lock held. */
static struct page *
page_in_range(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct page *p = page_after(vn, start);

	return p != NULL && p->pos < end ? p : NULL;
}

/* Clear what the range has of a page that is only partly in it. */
static void
page_clear(struct page *p, int64_t start, int64_t end)
{
	int64_t size = p->vn->mnt->pagesize;
	int64_t from = max_t(int64_t, start - p->pos, 0);
	int64_t to = end - p->pos < size ? end - p->pos : size;

	memset(p->data + from, 0, to - from);
}

void
os_vn_discard(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct os_mount *m = vn->mnt;
	int64_t size = m->pagesize, next;
	struct page *p;

	os_spin_enter(&m->lock);
	while ((p = page_in_range(vn, start, end)) != NULL) {
		if (p->busy || p->writing) {
			os_cv_wait(&m->cv, &m->lock);
			continue;
		}
		next = p->pos + size;
		if (p->pos >= start && next <= end)
			page_remove(p);
		else
			page_clear(p, start, end);
		start = next;
	}
	os_spin_exit(&m->lock);
}

int
os_vn_invalidate(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct os_mount *m = vn->mnt;
	struct page *p;
	int error = 0;

	os_spin_enter(&m->lock);
	while ((p = page_in_range(vn, start, end)) != NULL) {
		if (p->busy) {
			os_cv_wait(&m->cv, &m->lock);
			continue;
		}
		start = p->pos + m->pagesize;
		if (p->dirty || p->writing)
			error = EBUSY;
		else
			page_remove(p);
	}
	os_spin_exit(&m->lock);
	return error;
}

/* The inode has the size, and we have no use for a copy. */
void
os_vn_setsize(struct os_vnode *vn, int64_t size)
{
}

/*
 * What is dirty
 */
bool
os_vn_next_dirty(struct os_vnode *vn, int64_t *start, int64_t *end)
{
	struct os_mount *m = vn->mnt;
	int64_t last = *end;
	struct page *p;
	bool found = false;

	os_spin_enter(&m->lock);
	for (p = page_in_range(vn, *start, last);
	    p != NULL && p->pos < last; p = p->next) {
		if (!p->dirty && !p->writing) {
			if (found)
				break;
			continue;
		}
		if (found && p->pos != *end)
			break;
		if (!found)
			*start = max_t(int64_t, *start, p->pos);
		*end = p->pos + m->pagesize;
		found = true;
	}
	os_spin_exit(&m->lock);
	return found;
}

bool
os_vn_dirty(struct os_vnode *vn)
{
	int64_t start = 0, end = OS_VN_EOF;

	return os_vn_next_dirty(vn, &start, &end);
}

/*
 * Space that was reserved for data has to have the data: only writing that
 * back turns it into blocks.  Returns the place of the first that has none, or
 * -1.
 */

/* With both locks of the file held; what is being written changes the map. */
static bool
is_reserved(struct inode *ip, int64_t pos, int64_t eof, struct iomap *map)
{

	return xport_read_map(ip, pos, eof - pos, map) == 0 &&
	    map->type == IOMAP_DELALLOC;
}

static int64_t
first_unbacked(struct os_vnode *vn)
{
	int64_t pos, next, start, end, eof = i_size_read(vn->ip);
	struct iomap map;

	for (pos = 0; pos < eof; pos = next) {
		if (xport_read_map(vn->ip, pos, eof - pos, &map) != 0)
			return -1;		/* it was shut down */
		next = map.offset + map.length;
		if (map.type != IOMAP_DELALLOC)
			continue;
		start = pos;
		end = min(next, eof);
		if (os_vn_next_dirty(vn, &start, &end) && start == pos)
			next = end;
		else if (is_reserved(vn->ip, pos, eof, &map))
			return pos;
		else
			next = pos;		/* it was written just now */
	}
	return -1;
}

int64_t
vn_unbacked(struct os_vnode *vn)
{
	int64_t pos;

	if (!S_ISREG(vn->ip->i_mode))
		return -1;
	inode_lock_shared(vn->ip);
	filemap_invalidate_lock(vn->ip->i_mapping);
	pos = first_unbacked(vn);
	filemap_invalidate_unlock(vn->ip->i_mapping);
	inode_unlock_shared(vn->ip);
	return pos;
}

/*
 * Write back
 */
static void
page_done(struct xport_wb *wb, int error)
{
	struct page *p = wb->arg;
	struct os_vnode *vn = p->vn;
	struct os_mount *m = vn->mnt;

	os_spin_enter(&m->lock);
	p->writing = false;
	if (error != 0)
		vn->error = error;
	os_cv_broadcast(&m->cv);
	os_spin_exit(&m->lock);
}

/* The next write to a mapping has to ask again. */
static struct xport_wb *
page_start(struct page *p)
{

	p->writing = true;
	p->dirty = false;
	p->mapped = false;
	p->wb.pos = p->pos;
	p->wb.len = p->vn->mnt->pagesize;
	p->wb.data = p->data;
	p->wb.done = page_done;
	p->wb.arg = p;
	return &p->wb;
}

/*
 * Take the next pages to write from the range, and move its start.  The lock is
 * held.
 */
static unsigned int
gather(struct os_vnode *vn, int64_t *start, int64_t end,
    struct xport_wb *wbs[BATCH])
{
	struct os_mount *m = vn->mnt;
	struct page *p;
	unsigned int n = 0;

	while (n < BATCH && (p = page_in_range(vn, *start, end)) != NULL) {
		if (p->dirty && (p->busy || p->writing)) {
			if (n > 0)
				break;
			os_cv_wait(&m->cv, &m->lock);
			continue;
		}
		*start = p->pos + m->pagesize;
		if (p->dirty)
			wbs[n++] = page_start(p);
	}
	return n;
}

/* Errors are kept in vn->error by page_done. */
static void
write_range(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct xport_wb *wbs[BATCH];
	struct os_mount *m = vn->mnt;
	unsigned int n;

	os_spin_enter(&m->lock);
	while ((n = gather(vn, &start, end, wbs)) != 0) {
		os_spin_exit(&m->lock);
		(void)xport_writeback(vn->ip, wbs, n);
		os_spin_enter(&m->lock);
	}
	os_spin_exit(&m->lock);
}

int
os_vn_sync(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct os_mount *m = vn->mnt;
	struct page *p;
	int error;

	write_range(vn, start, end);
	os_spin_enter(&m->lock);
	while ((p = page_in_range(vn, start, end)) != NULL) {
		if (p->writing)
			os_cv_wait(&m->cv, &m->lock);
		else
			start = p->pos + m->pagesize;
	}
	error = vn->error;
	vn->error = 0;
	os_spin_exit(&m->lock);
	return error;
}

void
os_vn_flush(struct os_vnode *vn)
{
	struct os_mount *m = vn->mnt;

	os_spin_enter(&m->lock);
	vn->flush = true;
	m->kick = true;
	os_cv_broadcast(&m->cv);
	os_spin_exit(&m->lock);
}

/* A file to be flushed, with a reference.  The lock is held. */
static struct os_vnode *
flusher_next(struct os_mount *m)
{
	struct os_vnode *vn;

	for (vn = m->vnodes; vn != NULL; vn = vn->next) {
		if (!vn->flush || vn->dying)
			continue;
		vn->flush = false;
		if (vn->refs++ == 0)
			m->nunused--;
		return vn;
	}
	return NULL;
}

/* Now and then everything is due. */
static void
flusher_wait(struct os_mount *m, uint64_t *due)
{
	uint64_t now = os_uptime();
	struct os_vnode *vn;

	if (now >= *due) {
		for (vn = m->vnodes; vn != NULL; vn = vn->next)
			vn->flush = true;
		*due = now + FLUSH_EVERY;
	} else if (!m->kick) {
		(void)os_cv_timedwait(&m->cv, &m->lock, *due - now);
	}
	m->kick = false;
}

void
cache_flusher(void *arg)
{
	struct os_mount *m = arg;
	struct os_vnode *vn;
	uint64_t due = 0;

	os_spin_enter(&m->lock);
	while (!m->stop) {
		vn = flusher_next(m);
		if (vn == NULL) {
			flusher_wait(m, &due);
			continue;
		}
		os_spin_exit(&m->lock);
		write_range(vn, 0, OS_VN_EOF);
		vn_put(vn);
		os_spin_enter(&m->lock);
	}
	os_spin_exit(&m->lock);
}

/*
 * The thread that frees memory.  It must not wait for anything XFS does.  It
 * writes a page itself where that is only a matter of sending it to the disk,
 * and leaves it to the flusher otherwise.
 */

/*
 * The lock is held, and released meanwhile.  The page stays busy and dirty
 * until it is known whether it will be written: somebody who wants all data on
 * the disk must not take it for being on its way there.
 */
static void
pager_write(struct page *p)
{
	struct os_vnode *vn = p->vn;
	struct os_mount *m = vn->mnt;
	struct xport_wb *wb = page_start(p);
	int error;

	p->busy = true;
	p->dirty = true;
	os_spin_exit(&m->lock);
	os_user_set_reclaim(true);
	error = xport_writeback_nowait(vn->ip, wb);
	os_user_set_reclaim(false);
	os_spin_enter(&m->lock);
	p->busy = false;
	os_cv_broadcast(&m->cv);
	if (error == 0) {
		p->dirty = false;
		m->pager_wrote++;
		return;
	}
	p->writing = false;
	vn->flush = true;
	m->pager_left++;
	m->kick = true;
}

/* Returns whether it got anywhere. */
static bool
pager_page(struct os_mount *m)
{
	struct page *p;

	for (p = m->oldest; p != NULL; p = p->newer) {
		if (p->busy || p->writing || p->vn->dying)
			continue;
		if (!p->dirty) {
			page_remove(p);
			return true;
		}
		if (p->vn->flush)
			continue;	/* the flusher will see to it */
		pager_write(p);
		return true;
	}
	return false;
}

void
cache_pager(void *arg)
{
	struct os_mount *m = arg;

	os_spin_enter(&m->lock);
	while (!m->stop) {
		if (m->npages > m->maxpages && pager_page(m))
			continue;
		os_cv_wait(&m->cv, &m->lock);
	}
	os_spin_exit(&m->lock);
}

/*
 * Mapped files.  A page may be written to while it is marked as mapped, and is
 * marked so when there is space for it.
 */
struct store {
	struct os_vnode	*vn;
	int64_t		 pos;		/* of the page */
};

static int
store_ready(void *arg)
{
	struct store *s = arg;
	struct page *p;
	int error;

	error = page_get(s->vn, s->pos, true, &p);
	if (error != 0)
		return error;
	p->mapped = true;
	page_put(p, true);
	return 0;
}

static bool
store_try(struct os_vnode *vn, int64_t pos, size_t off, const char *data,
    size_t n)
{
	struct os_mount *m = vn->mnt;
	struct page *p;
	bool ok;

	os_spin_enter(&m->lock);
	p = page_find(vn, pos);
	ok = p != NULL && p->mapped && !p->busy;
	if (ok)
		memcpy(p->data + off, data, n);
	os_spin_exit(&m->lock);
	return ok;
}

int
vn_store(struct os_vnode *vn, int64_t pos, const char *data, size_t len)
{
	size_t size = vn->mnt->pagesize, off, n, done;
	struct store s = { .vn = vn };
	int error;

	for (done = 0; done < len; done += n) {
		off = (pos + done) & (size - 1);
		n = min(size - off, len - done);
		s.pos = pos + done - off;
		while (!store_try(vn, s.pos, off, data + done, n)) {
			error = xport_write_fault(vn->ip, s.pos, size,
			    store_ready, &s);
			if (error != 0 && error != EAGAIN)
				return error;
		}
	}
	return 0;
}
