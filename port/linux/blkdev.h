/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_BLKDEV_H_
#define _PORT_LINUX_BLKDEV_H_

/*
 * Block devices
 */

#include <linux/bio.h>
#include <linux/blk_types.h>
#include <linux/fs.h>
#include <linux/module.h>

#define bdev_read_only(b)		os_bdev_readonly((b)->bd_os)
#define bdev_logical_block_size(b)	os_bdev_sector_size((b)->bd_os)
#define bdev_write_cache(b)		os_bdev_has_write_cache((b)->bd_os)
#define bdev_is_partition(b)		((void)(b), false)
#define bdev_dma_alignment(b)		(bdev_logical_block_size(b) - 1)

/* Whether zeroes can be written without the data being sent. */
#define bdev_write_zeroes_unmap_sectors(b)	((void)(b), 0)

/*
 * os_bdev_submit takes a discard of any length and splits it, so the limit is
 * only what fits in a bio.
 */
#define bdev_max_discard_sectors(b)					\
	(os_bdev_can_discard((b)->bd_os) ? UINT_MAX >> 9 : 0U)
#define bdev_discard_granularity(b)	os_bdev_phys_sector_size((b)->bd_os)

/* Writes that a power failure cannot tear, and checksums kept by the device. */
#define bdev_can_atomic_write(b)		((void)(b), false)
#define bdev_atomic_write_unit_min_bytes(b)	((void)(b), 0U)
#define bdev_atomic_write_unit_max_bytes(b)	((void)(b), 0U)
#define bdev_stable_writes(b)			((void)(b), false)
#define bdev_has_integrity_csum(b)		((void)(b), false)
#define bdev_get_integrity(b)	((void)(b), (struct blk_integrity *)NULL)
#define blk_integrity_profile_name(bi)		((void)(bi), "")

struct blk_integrity;

/*
 * XFS alone uses the device while it is mounted.  Keeping others out, and
 * their cached blocks written back before the mount, is for the system.
 */
static inline int
sync_blockdev(struct block_device *b)
{
	return 0;
}

#define invalidate_bdev(b)	((void)(b))

/* There is no way to freeze a mount through its device. */
#define bdev_freeze(b)		((void)(b), -EOPNOTSUPP)

static inline int
bdev_thaw(struct block_device *b)
{
	return 0;
}

#define bdev_validate_blocksize		xport_bdev_validate_blocksize
#define blkdev_issue_flush		xport_blkdev_issue_flush
#define blkdev_issue_zeroout		xport_blkdev_issue_zeroout
#define __blkdev_issue_discard		xport_blkdev_issue_discard
#define sb_min_blocksize		xport_sb_min_blocksize

int	 bdev_validate_blocksize(struct block_device *, int);
int	 blkdev_issue_flush(struct block_device *);
int	 blkdev_issue_zeroout(struct block_device *, sector_t, sector_t, gfp_t,
	    unsigned int flags);
int	 sb_min_blocksize(struct super_block *, int);

/*
 * Prepare to discard a range.  *biop is what an earlier call left, or NULL; on
 * return it is the last bio of a chain, which the caller submits.
 */
void	 __blkdev_issue_discard(struct block_device *, sector_t, sector_t,
	    gfp_t, struct bio **biop);

/* Requests go to the device at once; it sorts and merges them itself. */
struct blk_plug {
	int	 dummy;
};

#define blk_start_plug(p)	((void)((p)->dummy = 0))
#define blk_finish_plug(p)	((void)(p))

struct backing_dev_info {
	unsigned long	 io_pages;
	unsigned long	 ra_pages;
};

struct gendisk {
	struct backing_dev_info	*bdi;
};

#endif /* _PORT_LINUX_BLKDEV_H_ */
