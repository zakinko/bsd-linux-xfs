/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Requests to a block device.  See linux/bio.h.
 *
 * bi_remaining counts what the bio still waits for: one for submit_bio
 * itself, one for each piece given to the system and one for each bio chained
 * to it.  Whoever brings it to zero ends the bio.
 */

#include <linux/bio.h>
#include <linux/blkdev.h>
#include <linux/completion.h>
#include <linux/kernel.h>
#include <linux/printk.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

static struct workqueue_struct *bio_wq;

int
xport_bio_start(void)
{
	bio_wq = alloc_workqueue("xfs-bio", WQ_MEM_RECLAIM | WQ_HIGHPRI, 0);
	return bio_wq == NULL ? -ENOMEM : 0;
}

void
xport_bio_stop(void)
{
	destroy_workqueue(bio_wq);
	bio_wq = NULL;
}

void
bio_init(struct bio *bio, struct block_device *bdev, struct bio_vec *vec,
    unsigned short nvecs, blk_opf_t opf)
{
	memset(bio, 0, sizeof(*bio));
	bio->bi_bdev = bdev;
	bio->bi_opf = opf;
	bio->bi_io_vec = vec;
	bio->bi_max_vecs = nvecs;
	atomic_set(&bio->bi_remaining, 1);
}

struct bio *
bio_alloc(struct block_device *bdev, unsigned short nvecs, blk_opf_t opf,
    gfp_t gfp)
{
	struct bio *bio;

	bio = kmalloc(sizeof(*bio) + nvecs * sizeof(struct bio_vec),
	    gfp | __GFP_NOFAIL);
	bio_init(bio, bdev, (struct bio_vec *)(bio + 1), nvecs, opf);
	return bio;
}

void
bio_put(struct bio *bio)
{
	kfree(bio);
}

unsigned int
bio_add_virt(struct bio *bio, void *p, unsigned int len)
{
	struct bio_vec *bv;

	if (bio->bi_vcnt == bio->bi_max_vecs ||
	    len > UINT_MAX - bio->bi_iter.bi_size)
		return 0;
	bv = &bio->bi_io_vec[bio->bi_vcnt++];
	bv->bv_addr = p;
	bv->bv_len = len;
	bio->bi_iter.bi_size += len;
	return len;
}

/* Take len bytes, less than there are, off the front of the memory. */
static void
bio_advance_vecs(struct bio *bio, unsigned int len)
{
	struct bio_vec *bv = bio->bi_io_vec;
	unsigned int i = 0;

	while (len >= bv[i].bv_len)
		len -= bv[i++].bv_len;
	bv[i].bv_addr += len;
	bv[i].bv_len -= len;
	bio->bi_vcnt -= i;
	memmove(bv, bv + i, bio->bi_vcnt * sizeof(*bv));
}

struct bio *
bio_split(struct bio *bio, int sectors, gfp_t gfp, struct bio_set *bs)
{
	struct bio *front;
	unsigned int i, n, len;

	if (sectors <= 0 || (unsigned int)sectors >= bio_sectors(bio))
		os_panic("bio_split: %d sectors of %u", sectors,
		    bio_sectors(bio));

	front = bio_alloc(bio->bi_bdev, bio->bi_vcnt, bio->bi_opf, gfp);
	front->bi_iter.bi_sector = bio->bi_iter.bi_sector;
	len = (unsigned int)sectors << 9;
	for (i = 0; len > 0; i++) {
		n = min(len, bio->bi_io_vec[i].bv_len);
		bio_add_virt_nofail(front, bio->bi_io_vec[i].bv_addr, n);
		len -= n;
	}

	bio_advance_vecs(bio, front->bi_iter.bi_size);
	bio->bi_iter.bi_sector += sectors;
	bio->bi_iter.bi_size -= front->bi_iter.bi_size;
	return front;
}

/*
 * The end of a bio
 */

/* Marks a bio whose bi_private is the one it is chained to. */
static void
bio_chain_end(struct bio *bio)
{
	os_panic("bio_chain_end");
}

void
bio_chain(struct bio *bio, struct bio *parent)
{
	bio->bi_private = parent;
	bio->bi_end_io = bio_chain_end;
	atomic_inc(&parent->bi_remaining);
}

static void
bio_set_status(struct bio *bio, blk_status_t status)
{
	if (status != 0)
		cmpxchg(&bio->bi_status, 0, status);
}

/* Drop one of bi_remaining.  A chain may be long, so go up it in a loop. */
static void
bio_drop(struct bio *bio)
{
	struct bio *parent;

	while (atomic_dec_and_test(&bio->bi_remaining)) {
		if (bio->bi_end_io != bio_chain_end) {
			bio->bi_end_io(bio);
			return;
		}
		parent = bio->bi_private;
		bio_set_status(parent, bio->bi_status);
		bio_put(bio);
		bio = parent;
	}
}

static void
bio_io_done(struct os_io *io, int error)
{
	struct bio *bio = io->arg;

	bio_set_status(bio, error);
	bio_drop(bio);
}

void
bio_endio(struct bio *bio)
{
	bio_drop(bio);
}

/*
 * Submission
 */
static void
bio_submit_io(struct bio *bio, struct os_io *io, int op, void *data,
    uint64_t offset, uint64_t length, unsigned int flags)
{
	memset(io, 0, sizeof(*io));
	io->bdev = bio->bi_bdev->bd_os;
	io->op = op;
	io->flags = flags;
	io->offset = offset;
	io->length = length;
	io->data = data;
	io->done = bio_io_done;
	io->arg = bio;
	atomic_inc(&bio->bi_remaining);
	os_bdev_submit(io);
}

static void
bio_submit_data(struct bio *bio, int op, unsigned int flags)
{
	uint64_t offset = (uint64_t)bio->bi_iter.bi_sector << 9;
	struct bio_vec *bv;
	unsigned int i;

	for (i = 0; i < bio->bi_vcnt; i++) {
		bv = &bio->bi_io_vec[i];
		bio_submit_io(bio, &bv->bv_io, op, bv->bv_addr, offset,
		    bv->bv_len, flags);
		offset += bv->bv_len;
	}
}

static unsigned int
bio_io_flags(const struct bio *bio)
{
	unsigned int flags = 0;

	if (bio->bi_opf & REQ_PREFLUSH)
		flags |= OS_IOF_PREFLUSH;
	if (bio->bi_opf & REQ_FUA)
		flags |= OS_IOF_FUA;
	if (bio->bi_opf & REQ_META)
		flags |= OS_IOF_META;
	return flags;
}

static void
bio_submit(struct bio *bio)
{
	switch (bio->bi_opf & REQ_OP_MASK) {
	case REQ_OP_READ:
		bio_submit_data(bio, OS_IO_READ, bio_io_flags(bio));
		break;
	case REQ_OP_WRITE:
		bio_submit_data(bio, OS_IO_WRITE, bio_io_flags(bio));
		break;
	case REQ_OP_DISCARD:
		bio_submit_io(bio, &bio->bi_flush, OS_IO_DISCARD, NULL,
		    (uint64_t)bio->bi_iter.bi_sector << 9,
		    bio->bi_iter.bi_size, 0);
		break;
	default:
		os_panic("submit_bio: operation %#x", bio->bi_opf);
	}
}

/*
 * The write cache must be empty before the first of several pieces is
 * written, and the system only promises that for one.  So the flush goes
 * first, and since requests are made by threads only, a worker sends the
 * rest.
 */
static void
bio_preflush_work(struct work_struct *work)
{
	struct bio *bio = container_of(work, struct bio, bi_work);

	if (bio->bi_status == 0) {
		bio->bi_opf &= ~REQ_PREFLUSH;
		bio_submit(bio);
	}
	bio_drop(bio);
}

static void
bio_preflush_done(struct os_io *io, int error)
{
	struct bio *bio = io->arg;

	bio_set_status(bio, error);
	queue_work(bio_wq, &bio->bi_work);
}

static void
bio_submit_preflush(struct bio *bio)
{
	struct os_io *io = &bio->bi_flush;

	INIT_WORK(&bio->bi_work, bio_preflush_work);
	memset(io, 0, sizeof(*io));
	io->bdev = bio->bi_bdev->bd_os;
	io->op = OS_IO_FLUSH;
	io->done = bio_preflush_done;
	io->arg = bio;
	os_bdev_submit(io);
}

void
submit_bio(struct bio *bio)
{
	if (bio->bi_opf & REQ_PREFLUSH) {
		if (bio->bi_vcnt > 1) {
			bio_submit_preflush(bio);
			return;
		}
		if (bio->bi_vcnt == 0)
			bio_submit_io(bio, &bio->bi_flush, OS_IO_FLUSH, NULL,
			    0, 0, 0);
	}
	bio_submit(bio);
	bio_drop(bio);
}

static void
bio_wait_end(struct bio *bio)
{
	complete(bio->bi_private);
}

int
submit_bio_wait(struct bio *bio)
{
	DECLARE_COMPLETION_ONSTACK(done);

	bio->bi_private = &done;
	bio->bi_end_io = bio_wait_end;
	submit_bio(bio);
	wait_for_completion(&done);
	return blk_status_to_errno(bio->bi_status);
}

/*
 * Whole operations
 */
int
bdev_rw_virt(struct block_device *bdev, sector_t sector, void *data,
    size_t len, enum req_op op)
{
	struct bio_vec bv;
	struct bio bio;

	if (len > UINT_MAX)
		return -EIO;
	bio_init(&bio, bdev, &bv, 1, op);
	bio.bi_iter.bi_sector = sector;
	bio_add_virt_nofail(&bio, data, len);
	return submit_bio_wait(&bio);
}

int
blkdev_issue_flush(struct block_device *bdev)
{
	struct bio bio;

	bio_init(&bio, bdev, NULL, 0, REQ_OP_WRITE | REQ_PREFLUSH);
	return submit_bio_wait(&bio);
}

int
blkdev_issue_zeroout(struct block_device *bdev, sector_t sector, sector_t nr,
    gfp_t gfp, unsigned int flags)
{
	const sector_t chunk = 65536 >> 9;
	sector_t n;
	void *zeroes;
	int error = 0;

	zeroes = kvzalloc(chunk << 9, gfp);
	if (zeroes == NULL)
		return -ENOMEM;
	for (; nr > 0 && error == 0; sector += n, nr -= n) {
		n = min(nr, chunk);
		error = bdev_rw_virt(bdev, sector, zeroes, n << 9,
		    REQ_OP_WRITE);
	}
	kvfree(zeroes);
	return error;
}

void
__blkdev_issue_discard(struct block_device *bdev, sector_t sector,
    sector_t nr, gfp_t gfp, struct bio **biop)
{
	const sector_t chunk = 1U << 22;	/* 2 GB; bi_size holds 4 */
	struct bio *bio;
	sector_t n;

	for (; nr > 0; sector += n, nr -= n) {
		n = min(nr, chunk);
		bio = bio_alloc(bdev, 0, REQ_OP_DISCARD, gfp);
		bio->bi_iter.bi_sector = sector;
		bio->bi_iter.bi_size = n << 9;
		if (*biop != NULL) {
			bio_chain(*biop, bio);
			submit_bio(*biop);
		}
		*biop = bio;
	}
}

const char *
xport_bdev_name(const struct block_device *bdev)
{
	return os_bdev_name(bdev->bd_os);
}

int
bdev_validate_blocksize(struct block_device *bdev, int size)
{
	if (size < 512 || !is_power_of_2(size) ||
	    (unsigned int)size < bdev_logical_block_size(bdev))
		return -EINVAL;
	return 0;
}

/* The smallest block both can use, or 0 if there is none. */
int
sb_min_blocksize(struct super_block *sb, int size)
{
	int sector = bdev_logical_block_size(sb->s_bdev);

	if (size < sector)
		size = sector;
	if (!is_power_of_2(size))
		return 0;
	sb->s_blocksize = size;
	sb->s_blocksize_bits = ilog2(size);
	return size;
}
