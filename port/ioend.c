/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Writing cached data back.  See linux/iomap.h for what an ioend is, and
 * xport_writeback in xport.h for what the system knows of it.
 *
 * wb_left counts the ioends that have a part of the data, and one more while
 * there may be further ones to come.
 */

#include <linux/bug.h>
#include <linux/iomap.h>
#include <linux/list_sort.h>
#include <linux/minmax.h>
#include <linux/slab.h>

#include "xport.h"

/*
 * Memory.  Data has to get out also when there is no memory left, or none
 * will become free.  So there are some ioends to fall back on.  Those come
 * back when the device is done with them, or after a transaction that has its
 * space in the log already, or gets it from others like it.
 */
#define NRESERVE	16

static DEFINE_SPINLOCK(reserve_lock);
static LIST_HEAD(reserve);
static unsigned int nreserve;

int
xport_ioend_start(void)
{
	struct iomap_ioend *ioend;

	while (nreserve < NRESERVE) {
		ioend = kmalloc(sizeof(*ioend), GFP_KERNEL);
		if (ioend == NULL) {
			xport_ioend_stop();
			return -ENOMEM;
		}
		list_add(&ioend->io_list, &reserve);
		nreserve++;
	}
	return 0;
}

void
xport_ioend_stop(void)
{
	struct iomap_ioend *ioend;

	while (!list_empty(&reserve)) {
		ioend = list_first_entry(&reserve, struct iomap_ioend,
		    io_list);
		list_del(&ioend->io_list);
		kfree(ioend);
		nreserve--;
	}
}

static struct iomap_ioend *
reserve_take(void)
{
	struct iomap_ioend *ioend = NULL;

	spin_lock(&reserve_lock);
	if (nreserve > 0) {
		ioend = list_first_entry(&reserve, struct iomap_ioend,
		    io_list);
		list_del(&ioend->io_list);
		nreserve--;
	}
	spin_unlock(&reserve_lock);
	return ioend;
}

/* The reserve holds what is nobody's, so the wakeup may touch it no more. */
static void
reserve_put(struct iomap_ioend *ioend)
{
	spin_lock(&reserve_lock);
	list_add(&ioend->io_list, &reserve);
	nreserve++;
	spin_unlock(&reserve_lock);
	wake_up_var(&nreserve);
}

static struct iomap_ioend *
ioend_alloc_nowait(void)
{
	struct iomap_ioend *ioend;

	ioend = kmalloc(sizeof(*ioend), GFP_ATOMIC | __GFP_NOWARN);
	if (ioend != NULL) {
		ioend->io_reserve = false;
		return ioend;
	}
	ioend = reserve_take();
	if (ioend != NULL)
		ioend->io_reserve = true;
	return ioend;
}

static struct iomap_ioend *
ioend_alloc(void)
{
	struct iomap_ioend *ioend;

	wait_var_event(&nreserve, (ioend = ioend_alloc_nowait()) != NULL);
	return ioend;
}

static void
ioend_free(struct iomap_ioend *ioend)
{
	if (ioend->io_reserve)
		reserve_put(ioend);
	else
		kfree(ioend);
}

/*
 * The end
 */
static void
wb_error(struct xport_wb *wb, int error)
{
	if (error != 0)
		cmpxchg(&wb->wb_error, 0, xport_errno_out(error));
}

static void
wb_put(struct xport_wb *wb)
{
	if (atomic_dec_and_test(&wb->wb_left))
		wb->done(wb, wb->wb_error);
}

static void
ioend_finish(struct iomap_ioend *ioend, int error)
{
	unsigned int i;

	for (i = 0; i < ioend->io_npieces; i++) {
		wb_error(ioend->io_wb[i], error);
		wb_put(ioend->io_wb[i]);
	}
	ioend_free(ioend);
}

/* Any context.  io_list has those merged into this one. */
void
iomap_finish_ioends(struct iomap_ioend *ioend, int error)
{
	struct iomap_ioend *next;
	struct list_head merged;

	list_replace_init(&ioend->io_list, &merged);
	ioend_finish(ioend, error);
	while (!list_empty(&merged)) {
		next = list_first_entry(&merged, struct iomap_ioend, io_list);
		list_del(&next->io_list);
		ioend_finish(next, error);
	}
}

static void
ioend_end_bio(struct bio *bio)
{
	iomap_finish_ioends(iomap_ioend_from_bio(bio),
	    blk_status_to_errno(bio->bi_status));
}

static int
ioend_compare(void *arg, const struct list_head *a, const struct list_head *b)
{
	const struct iomap_ioend *x = list_entry(a, struct iomap_ioend,
	    io_list);
	const struct iomap_ioend *y = list_entry(b, struct iomap_ioend,
	    io_list);

	return x->io_offset < y->io_offset ? -1 : x->io_offset > y->io_offset;
}

void
iomap_sort_ioends(struct list_head *list)
{
	list_sort(NULL, list, ioend_compare);
}

static bool
ioend_continues(const struct iomap_ioend *a, const struct iomap_ioend *b)
{
	return a->io_bio.bi_status == b->io_bio.bi_status &&
	    a->io_flags == b->io_flags &&
	    a->io_offset + (loff_t)a->io_size == b->io_offset &&
	    a->io_sector + (a->io_size >> 9) == b->io_sector &&
	    a->io_size <= SIZE_MAX - b->io_size;
}

void
iomap_ioend_try_merge(struct iomap_ioend *ioend, struct list_head *more)
{
	struct iomap_ioend *next;

	while (!list_empty(more)) {
		next = list_first_entry(more, struct iomap_ioend, io_list);
		if (!ioend_continues(ioend, next))
			break;
		list_move_tail(&next->io_list, &ioend->io_list);
		ioend->io_size += next->io_size;
	}
}

/*
 * Making requests
 */
static struct iomap_ioend *
ioend_new(struct iomap_writepage_ctx *wpc, struct iomap_ioend *ioend,
    loff_t pos, u16 flags)
{
	bool of_reserve = ioend->io_reserve;
	struct iomap *map = &wpc->iomap;

	memset(ioend, 0, offsetof(struct iomap_ioend, io_vecs));
	INIT_LIST_HEAD(&ioend->io_list);
	ioend->io_reserve = of_reserve;
	ioend->io_inode = wpc->inode;
	ioend->io_offset = pos;
	ioend->io_flags = flags;
	ioend->io_sector = (map->addr + (u64)(pos - map->offset)) >> 9;
	bio_init(&ioend->io_bio, map->bdev, ioend->io_vecs,
	    XPORT_IOEND_PIECES, REQ_OP_WRITE);
	ioend->io_bio.bi_iter.bi_sector = ioend->io_sector;
	ioend->io_bio.bi_end_io = ioend_end_bio;
	return ioend;
}

/*
 * bi_size is what is written, whole blocks; io_size ends with the file.  They
 * differ in the last piece only, and nothing continues that.
 */
static bool
ioend_can_add(const struct iomap_ioend *ioend, const struct iomap *map,
    loff_t pos, unsigned int len, u16 flags)
{
	const struct bio *bio = &ioend->io_bio;

	return ioend->io_flags == flags &&
	    ioend->io_offset + (loff_t)ioend->io_size == pos &&
	    ioend->io_size == bio->bi_iter.bi_size &&
	    bio_end_sector(bio) ==
	    (map->addr + (u64)(pos - map->offset)) >> 9 &&
	    ioend->io_npieces < XPORT_IOEND_PIECES &&
	    len <= INT_MAX - bio->bi_iter.bi_size;
}

static void
ioend_add(struct iomap_ioend *ioend, struct folio *folio, loff_t pos,
    loff_t end_pos, unsigned int len)
{
	struct xport_wb *wb = folio->wb;

	bio_add_virt_nofail(&ioend->io_bio,
	    (char *)wb->data + (pos - folio->pos), len);
	atomic_inc(&wb->wb_left);
	ioend->io_wb[ioend->io_npieces++] = wb;
	ioend->io_size += min_t(loff_t, len, end_pos - pos);
}

static int
wpc_submit(struct iomap_writepage_ctx *wpc)
{
	int error;

	if (wpc->wb_ctx == NULL)
		return 0;
	error = wpc->ops->writeback_submit(wpc, 0);
	wpc->wb_ctx = NULL;
	return error;
}

static u16
ioend_flags(const struct iomap *map)
{
	u16 flags = 0;

	if (map->type == IOMAP_UNWRITTEN)
		flags |= IOMAP_IOEND_UNWRITTEN;
	if (map->flags & IOMAP_F_SHARED)
		flags |= IOMAP_IOEND_SHARED;
	return flags;
}

ssize_t
iomap_add_to_ioend(struct iomap_writepage_ctx *wpc, struct folio *folio,
    loff_t pos, loff_t end_pos, unsigned int len)
{
	struct iomap *map = &wpc->iomap;
	struct iomap_ioend *ioend = wpc->wb_ctx;
	u16 flags = ioend_flags(map);

	len = min_t(u64, len, map->offset + map->length - pos);
	if (map->type == IOMAP_HOLE)
		return len;	/* it has been truncated meanwhile */
	if (WARN_ON_ONCE(map->type != IOMAP_MAPPED &&
	    map->type != IOMAP_UNWRITTEN))
		return -EIO;

	if (ioend == NULL || !ioend_can_add(ioend, map, pos, len, flags)) {
		/* An error went to the data that was in it. */
		(void)wpc_submit(wpc);
		ioend = ioend_new(wpc, ioend_alloc(), pos, flags);
		wpc->wb_ctx = ioend;
	}
	ioend_add(ioend, folio, pos, end_pos, len);
	return len;
}

int
iomap_ioend_writeback_submit(struct iomap_writepage_ctx *wpc, int error)
{
	struct iomap_ioend *ioend = wpc->wb_ctx;

	if (error != 0) {
		ioend->io_bio.bi_status = errno_to_blk_status(error);
		bio_endio(&ioend->io_bio);
	} else {
		submit_bio(&ioend->io_bio);
	}
	return error;
}

/*
 * How much of the data is before the end of the file.  The rest of its last
 * block goes to the disk and is cleared for that; a mapping may have written
 * there.  Returns 0 if there is nothing to write.
 */
static loff_t
wb_end(struct inode *ip, struct xport_wb *wb)
{
	loff_t size = i_size_read(ip), end = wb->pos + (loff_t)wb->len;

	if (wb->pos >= size)
		return 0;
	if (end <= size)
		return end;
	memset((char *)wb->data + (size - wb->pos), 0, end - size);
	return size;
}

static int
wb_write(struct iomap_writepage_ctx *wpc, struct xport_wb *wb, loff_t end)
{
	struct folio folio = {
		.mapping = wpc->inode->i_mapping,
		.pos	= wb->pos,
		.size	= wb->len,
		.wb	= wb
	};
	loff_t mask = (loff_t)i_blocksize(wpc->inode) - 1;
	loff_t pos = wb->pos, stop = (end + mask) & ~mask;
	ssize_t n;

	while (pos < stop) {
		n = wpc->ops->writeback_range(wpc, &folio, pos, stop - pos,
		    end);
		if (n <= 0)
			return n < 0 ? n : -EIO;
		pos += n;
	}
	return 0;
}

bool
xport_wb_valid(const struct inode *ip, const struct xport_wb *wb)
{
	unsigned int mask = i_blocksize(ip) - 1;

	return wb->pos >= 0 && wb->len > 0 && wb->len <= INT_MAX &&
	    wb->pos <= INT64_MAX - (loff_t)wb->len &&
	    ((wb->pos | wb->len) & mask) == 0;
}

static void
wb_start(struct xport_wb *wb)
{
	wb->wb_error = 0;
	atomic_set(&wb->wb_left, 1);
}

int
iomap_writepages(struct iomap_writepage_ctx *wpc)
{
	struct writeback_control *wbc = wpc->wbc;
	struct xport_wb *wb;
	int error, first = 0;
	unsigned int i;
	loff_t end;

	for (i = 0; i < wbc->nwbs; i++) {
		wb = wbc->wbs[i];
		wb_start(wb);
		if (WARN_ON_ONCE(!xport_wb_valid(wpc->inode, wb)))
			error = -EINVAL;
		else if ((end = wb_end(wpc->inode, wb)) == 0)
			error = 0;	/* zeroes, or about to be discarded */
		else
			error = wb_write(wpc, wb, end);
		wb_error(wb, error);
		if (first == 0)
			first = error;
		wb_put(wb);
	}
	error = wpc_submit(wpc);
	return first != 0 ? first : error;
}

/*
 * For the thread that frees memory: the caller has found that the data goes
 * over one run of blocks that hold data already, end being where it ends.
 */
int
xport_wb_overwrite(struct inode *ip, struct xport_wb *wb,
    const struct iomap *map, loff_t end)
{
	struct iomap_writepage_ctx wpc = {
		.iomap	= *map,
		.inode	= ip
	};
	struct folio folio = {
		.pos	= wb->pos,
		.size	= wb->len,
		.wb	= wb
	};
	struct iomap_ioend *ioend;

	/* The file may have become shorter meanwhile. */
	if (wb_end(ip, wb) != end)
		return EAGAIN;
	ioend = ioend_alloc_nowait();
	if (ioend == NULL)
		return EAGAIN;
	wb_start(wb);
	ioend_new(&wpc, ioend, wb->pos, 0);
	ioend_add(ioend, &folio, wb->pos, end, wb->len);
	submit_bio(&ioend->io_bio);
	wb_put(wb);
	return 0;
}
