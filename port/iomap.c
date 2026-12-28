/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Walking the maps of a file.  See linux/iomap.h.
 */

#include <linux/bug.h>
#include <linux/iomap.h>
#include <linux/minmax.h>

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
	if (WARN_ON_ONCE(it->iomap.offset > it->pos ||
	    it->iomap.length <= (u64)(it->pos - it->iomap.offset)))
		return -EIO;
	it->mapped = true;
	return 1;
}

static void __attribute__((__noreturn__))
iomap_no_writing(const char *fn)
{
	os_panic("%s: writing files is not part of the port yet", fn);
}

int
iomap_zero_range(struct inode *ip, loff_t pos, loff_t len, bool *did_zero,
    iomap_next_t next, const struct iomap_write_ops *ops, void *private)
{
	iomap_no_writing(__func__);
}

int
iomap_truncate_page(struct inode *ip, loff_t pos, bool *did_zero,
    iomap_next_t next, const struct iomap_write_ops *ops, void *private)
{
	iomap_no_writing(__func__);
}

int
iomap_file_unshare(struct inode *ip, loff_t pos, loff_t len,
    iomap_next_t next, const struct iomap_write_ops *ops)
{
	iomap_no_writing(__func__);
}

unsigned int
iomap_fill_dirty_folios(struct iomap_iter *it, loff_t *start, loff_t end,
    unsigned int *flags)
{
	iomap_no_writing(__func__);
}

void
iomap_write_delalloc_release(struct inode *ip, loff_t start, loff_t end,
    unsigned int flags, struct iomap *map,
    void (*punch)(struct inode *, loff_t, loff_t, struct iomap *))
{
	iomap_no_writing(__func__);
}

int
generic_remap_file_range_prep(struct file *in, loff_t pos_in,
    struct file *out, loff_t pos_out, loff_t *len, unsigned int flags)
{
	iomap_no_writing(__func__);
}
