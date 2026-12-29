/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Walking the maps of a file, and changing its cached data on the way.  See
 * linux/iomap.h.
 */

#include <linux/bug.h>
#include <linux/iomap.h>
#include <linux/minmax.h>

#include "xport.h"

/* Tell XFS what became of the map, and move on. */
static int
iomap_iter_finish(struct iomap_iter *it, iomap_end_t end)
{
	u64 length = iomap_length(it);
	s64 done = it->processed;
	int error = 0;

	it->mapped = false;
	if (WARN_ON_ONCE(done > 0 && (u64)done > length))
		done = -EIO;
	if (end != NULL)
		error = end(it->inode, it->pos, length, done > 0 ? done : 0,
		    it->flags, &it->iomap);
	if (done < 0)
		return done;
	if (error < 0)
		return error;
	if (done == 0)
		it->len = 0;	/* the caller got nowhere: stop */
	it->pos += done;
	it->len -= min_t(u64, done, it->len);
	return 0;
}

static bool
map_covers(const struct iomap *map, loff_t pos)
{
	return map->offset <= pos && map->length > (u64)(pos - map->offset);
}

int
iomap_iter_step(struct iomap_iter *it, iomap_begin_t begin, iomap_end_t end)
{
	int error;

	if (it->mapped) {
		error = iomap_iter_finish(it, end);
		if (error != 0)
			return error;
	}
	if (it->len == 0)
		return 0;

	memset(&it->iomap, 0, sizeof(it->iomap));
	memset(&it->srcmap, 0, sizeof(it->srcmap));	/* IOMAP_HOLE */
	it->processed = 0;
	error = begin(it->inode, it->pos, it->len, it->flags, &it->iomap,
	    &it->srcmap);
	if (error < 0)
		return error;
	if (WARN_ON_ONCE(!map_covers(&it->iomap, it->pos)) ||
	    WARN_ON_ONCE(it->srcmap.type != IOMAP_HOLE &&
	    !map_covers(&it->srcmap, it->pos)))
		return -EIO;
	it->mapped = true;
	return 1;
}

/*
 * Changing cached data
 */

/* The system's object must be there to have cached data. */
static struct os_vnode *
iomap_vnode(struct inode *ip)
{
	struct os_vnode *vn = xport_inode_enter(ip);

	WARN_ON_ONCE(vn == NULL);
	return vn;
}

void
xport_size_raise(struct inode *ip, int64_t size)
{
	if (size > i_size_read(ip))
		i_size_write(ip, size);
}

/*
 * One piece of a write.  The system may have raised the size for all of it
 * before it copied less.
 */
static s64
write_piece(struct inode *ip, struct os_vnode *vn, struct os_uio *uio,
    loff_t pos, u64 len)
{
	loff_t old = i_size_read(ip);
	size_t done = 0;
	int error;

	error = os_vn_write(vn, uio, pos, len, &done);
	if (WARN_ON_ONCE(done > len))
		done = len;
	if (i_size_read(ip) > max_t(loff_t, old, pos + done))
		i_size_write(ip, max_t(loff_t, old, pos + done));
	xport_size_raise(ip, done > 0 ? pos + (loff_t)done : 0);
	if (done > 0)
		return done;
	return error != 0 ? -error : -EFAULT;
}

ssize_t
iomap_file_buffered_write(struct kiocb *iocb, struct iov_iter *from,
    iomap_next_t next, const struct iomap_write_ops *ops, void *private)
{
	struct iomap_iter it = {
		.inode	= file_inode(iocb->ki_filp),
		.pos	= iocb->ki_pos,
		.len	= iov_iter_count(from),
		.flags	= IOMAP_WRITE,
		.private = private
	};
	struct os_vnode *vn = iomap_vnode(it.inode);
	loff_t start = it.pos;
	u64 len;
	int error;

	if (vn == NULL)
		return -EIO;
	while ((error = next(&it)) > 0) {
		len = iomap_length(&it);
		it.processed = write_piece(it.inode, vn, from->uio, it.pos,
		    len);
		if (it.processed > 0)
			from->count -= it.processed;
	}
	xport_inode_exit(it.inode);
	iocb->ki_pos = it.pos;
	return it.pos > start ? it.pos - start : error;
}

/*
 * What is in the file now.  A shared block has its new place in iomap, which
 * was never written, and what a program sees in srcmap.
 */
static bool
reads_as_zero(const struct iomap_iter *it)
{
	const struct iomap *m = it->srcmap.type != IOMAP_HOLE ? &it->srcmap :
	    &it->iomap;

	return m->type == IOMAP_HOLE || m->type == IOMAP_UNWRITTEN;
}

/*
 * Data that is only in the cache can be anywhere, also over a hole that is
 * about to get blocks from the COW fork.  Once it has been written back the
 * map says all: nobody can add to it, as both locks are held.
 */
int
iomap_zero_range(struct inode *ip, loff_t pos, loff_t len, bool *did_zero,
    iomap_next_t next, const struct iomap_write_ops *ops, void *private)
{
	struct iomap_iter it = {
		.inode	= ip,
		.pos	= pos,
		.len	= len,
		.flags	= IOMAP_ZERO,
		.private = private
	};
	int64_t start = pos, end = pos + len;
	struct os_vnode *vn = iomap_vnode(ip);
	int error = 0;
	u64 n;

	if (vn == NULL)
		return -EIO;
	if (os_vn_next_dirty(vn, &start, &end))
		error = -os_vn_sync(vn, start, pos + len);
	while (error == 0 && (error = next(&it)) > 0) {
		n = iomap_length(&it);
		error = 0;
		if (!reads_as_zero(&it)) {
			error = -os_vn_zero(vn, it.pos, it.pos + n);
			if (did_zero != NULL)
				*did_zero = true;
		}
		it.processed = error != 0 ? error : (s64)n;
		error = 0;
	}
	xport_inode_exit(ip);
	return error;
}

int
iomap_truncate_page(struct inode *ip, loff_t pos, bool *did_zero,
    iomap_next_t next, const struct iomap_write_ops *ops, void *private)
{
	unsigned int bsize = i_blocksize(ip);
	unsigned int off = pos & (bsize - 1);

	if (off == 0)
		return 0;
	return iomap_zero_range(ip, pos, bsize - off, did_zero, next, ops,
	    private);
}

int
iomap_file_unshare(struct inode *ip, loff_t pos, loff_t len,
    iomap_next_t next, const struct iomap_write_ops *ops)
{
	loff_t size = i_size_read(ip);
	struct iomap_iter it = {
		.inode	= ip,
		.pos	= pos,
		.flags	= IOMAP_WRITE | IOMAP_UNSHARE
	};
	struct os_vnode *vn;
	int error;
	u64 n;

	if (pos >= size)
		return 0;
	it.len = min(len, size - pos);
	vn = iomap_vnode(ip);
	if (vn == NULL)
		return -EIO;
	while ((error = next(&it)) > 0) {
		n = iomap_length(&it);
		it.processed = n;
		if ((it.iomap.flags & IOMAP_F_SHARED) &&
		    it.srcmap.type != IOMAP_HOLE &&
		    it.srcmap.type != IOMAP_UNWRITTEN) {
			error = os_vn_redirty(vn, it.pos, it.pos + n);
			if (error != 0)
				it.processed = -error;
		}
	}
	xport_inode_exit(ip);
	return error;
}

/*
 * Space that stays reserved needs dirty data, as only writing that back turns
 * it into blocks.  Both callers are on their way out with an error, so there
 * is nothing to do about another one.
 */
static void
keep_reserved(struct inode *ip, struct os_vnode *vn, loff_t start, loff_t end)
{
	end = min_t(loff_t, end, i_size_read(ip));
	if (start < end)
		(void)os_vn_redirty(vn, start, end);
}

/*
 * The start and the end are those of blocks.  Data that is being written looks
 * dirty too, but may have been sent to the disk before the space was reserved,
 * and is clean soon.
 */
void
iomap_write_delalloc_release(struct inode *ip, loff_t start, loff_t end,
    unsigned int flags, struct iomap *map,
    void (*punch)(struct inode *, loff_t, loff_t, struct iomap *))
{
	struct os_vnode *vn = iomap_vnode(ip);
	loff_t mask = (loff_t)i_blocksize(ip) - 1;
	int64_t dstart, dend;

	while (vn != NULL && start < end) {
		dstart = start;
		dend = end;
		if (!os_vn_next_dirty(vn, &dstart, &dend))
			dstart = dend = end;
		keep_reserved(ip, vn, max_t(loff_t, start, dstart), dend);
		dstart &= ~mask;
		dend = (dend + mask) & ~mask;
		if (dstart > start)
			punch(ip, start, dstart - start, map);
		start = dend;
	}
	if (vn != NULL)
		xport_inode_exit(ip);
}

vm_fault_t
iomap_page_mkwrite(struct vm_fault *vmf, iomap_next_t next, void *private)
{
	struct inode *ip = file_inode(vmf->vma->vm_file);
	loff_t size = i_size_read(ip);
	struct iomap_iter it = {
		.inode	= ip,
		.pos	= vmf->pos,
		.flags	= IOMAP_WRITE | IOMAP_FAULT,
		.private = private
	};
	struct os_vnode *vn;
	int error;

	if (it.pos >= size)
		return VM_FAULT_SIGBUS;
	it.len = min_t(u64, vmf->len, size - it.pos);
	while ((error = next(&it)) > 0)
		it.processed = iomap_length(&it);
	if (error == 0)
		error = -vmf->ready(vmf->arg);
	/* XFS does not give back what it reserved for the first blocks. */
	if (error != 0 && it.pos > vmf->pos &&
	    (vn = iomap_vnode(ip)) != NULL) {
		keep_reserved(ip, vn, vmf->pos, it.pos);
		xport_inode_exit(ip);
	}
	vmf->error = error;
	return vmf_fs_error(error);
}

/*
 * Holes and data.  Space that was never written counts as a hole unless there
 * is dirty data in the cache for it.
 *
 * Data can be written back meanwhile, and is clean once the map says that it
 * is written.  So the cache has to be asked before the map: asked after it,
 * it may have nothing dirty for a map that is out of date.
 */
struct dirty_range {
	int64_t	start;
	int64_t	end;
};

static struct dirty_range
first_dirty(struct os_vnode *vn, int64_t start, int64_t end)
{
	struct dirty_range d = { start, end };

	if (vn == NULL || !os_vn_next_dirty(vn, &d.start, &d.end))
		d.start = d.end = end;
	return d;
}

/* Is there data at the start of the map?  *len is how far that goes. */
static bool
data_in_map(const struct iomap_iter *it, const struct dirty_range *d, u64 *len)
{

	*len = iomap_length(it);
	if (it->iomap.type != IOMAP_UNWRITTEN)
		return it->iomap.type != IOMAP_HOLE;
	if (d->start > it->pos) {
		*len = min_t(u64, *len, d->start - it->pos);
		return false;
	}
	*len = min_t(u64, *len, d->end - it->pos);
	return true;
}

static loff_t
iomap_seek(struct inode *ip, loff_t pos, iomap_next_t next, bool data)
{
	loff_t size = i_size_read(ip), found = -1;
	struct dirty_range dirty;
	struct iomap_iter it = {
		.inode	= ip,
		.pos	= pos,
		.flags	= IOMAP_REPORT
	};
	struct os_vnode *vn;
	int error = 0;
	u64 n;

	if (pos < 0 || pos >= size)
		return -ENXIO;
	it.len = size - pos;
	vn = xport_inode_enter(ip);
	while (found < 0) {
		dirty = first_dirty(vn, pos, size);
		error = next(&it);
		if (error <= 0)
			break;
		if (data_in_map(&it, &dirty, &n) == data)
			found = pos;
		it.processed = n;
		pos += n;
	}
	if (vn != NULL)
		xport_inode_exit(ip);
	if (found >= 0)
		return found;
	if (error < 0)
		return error;
	return data ? -ENXIO : size;	/* there is a hole at the end */
}

loff_t
iomap_seek_hole(struct inode *ip, loff_t pos, iomap_next_t next)
{
	return iomap_seek(ip, pos, next, false);
}

loff_t
iomap_seek_data(struct inode *ip, loff_t pos, iomap_next_t next)
{
	return iomap_seek(ip, pos, next, true);
}
