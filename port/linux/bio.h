/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_BIO_H_
#define _PORT_LINUX_BIO_H_

/*
 * Requests to a block device.
 *
 * A bio covers a run of sectors and the memory for it, in one or more
 * pieces.  Unlike in Linux the pieces are given by kernel address, and a piece
 * may be of any length.  port/bio.c hands each piece to os_bdev_submit().
 */

#include <linux/atomic.h>
#include <linux/blk_types.h>
#include <linux/gfp.h>
#include <linux/workqueue.h>

struct bio_vec {
	char			*bv_addr;
	unsigned int		 bv_len;
	struct os_io		 bv_io;
};

struct bvec_iter {
	sector_t		 bi_sector;	/* of 512 bytes */
	unsigned int		 bi_size;	/* bytes */
	unsigned int		 bi_offset;	/* not used */
};

/*
 * A bio is busy from submit_bio until bi_end_io is called, which happens
 * exactly once, perhaps in completion context, perhaps before submit_bio
 * returns.  bi_status then holds the first error met, of this bio or one
 * chained to it.
 */
struct bio {
	struct block_device	*bi_bdev;
	blk_opf_t		 bi_opf;
	blk_status_t		 bi_status;
	unsigned short		 bi_vcnt;
	unsigned short		 bi_max_vecs;
	struct bvec_iter	 bi_iter;
	void			(*bi_end_io)(struct bio *);
	void			*bi_private;
	atomic_t		 bi_remaining;	/* pieces and chained bios */
	struct work_struct	 bi_work;
	struct os_io		 bi_flush;
	struct bio_vec		*bi_io_vec;
};

struct bio_set;
#define fs_bio_set	(*(struct bio_set *)NULL)

#define bio_init		xport_bio_init
#define bio_alloc		xport_bio_alloc
#define bio_put			xport_bio_put
#define bio_split		xport_bio_split
#define bio_chain		xport_bio_chain
#define submit_bio		xport_submit_bio
#define submit_bio_wait		xport_submit_bio_wait
#define bio_add_virt		xport_bio_add_virt
#define bdev_rw_virt		xport_bdev_rw_virt

void	 bio_init(struct bio *, struct block_device *, struct bio_vec *,
	    unsigned short nvecs, blk_opf_t);

/* gfp must allow sleeping; the call then does not fail. */
struct bio *bio_alloc(struct block_device *, unsigned short nvecs, blk_opf_t,
	    gfp_t);
void	 bio_put(struct bio *);

/*
 * Split off the first sectors as a new bio, which the caller submits.  The
 * two share memory for data but nothing else.
 */
struct bio *bio_split(struct bio *, int sectors, gfp_t, struct bio_set *);

/* parent does not end before bio has, and bio needs no bi_end_io. */
void	 bio_chain(struct bio *bio, struct bio *parent);
void	 submit_bio(struct bio *);
int	 submit_bio_wait(struct bio *);

/* The number of bytes added: all, or 0 when there are no pieces left. */
unsigned int bio_add_virt(struct bio *, void *, unsigned int);
int	 bdev_rw_virt(struct block_device *, sector_t, void *, size_t,
	    enum req_op);

static inline void
bio_add_virt_nofail(struct bio *bio, void *p, unsigned int len)
{
	if (bio_add_virt(bio, p, len) != len)
		os_panic("bio_add_virt_nofail");
}

static inline bool
bio_add_vmalloc(struct bio *bio, void *p, unsigned int len)
{
	return bio_add_virt(bio, p, len) == len;
}

#define bio_add_vmalloc_chunk(bio, p, len)	bio_add_virt(bio, p, len)

/* For xport_init and xport_fini. */
int	 xport_bio_start(void);
void	 xport_bio_stop(void);

/* One piece is enough for any amount of memory. */
#define bio_max_segs(n)			((void)(n), 1U)
#define bio_add_max_vecs(p, len)	((void)(p), (void)(len), 1U)

/*
 * End a bio that is not submitted.  Completion of data may always run in
 * completion context here, and what needs a thread has a workqueue.
 */
#define bio_endio		xport_bio_endio
void	 bio_endio(struct bio *);

static inline void
bio_io_error(struct bio *bio)
{
	bio->bi_status = BLK_STS_IOERR;
	bio_endio(bio);
}

#define BIO_COMPLETE_IN_TASK		0
#define bio_set_flag(bio, flag)		((void)(bio))
#define bio_clear_flag(bio, flag)	((void)(bio))
#define bio_is_zone_append(bio)		((void)(bio), false)

/* Checksums that a device keeps with the data are not supported. */
#define bio_integrity(bio)		((void)(bio), false)
#define fs_bio_integrity_alloc(bio)	((void)(bio))
#define fs_bio_integrity_free(bio)	((void)(bio))

#define bio_uninit(bio)			((void)(bio))
#define bio_sectors(bio)		((bio)->bi_iter.bi_size >> 9)
#define bio_end_sector(bio)						\
	((bio)->bi_iter.bi_sector + bio_sectors(bio))

#endif /* _PORT_LINUX_BIO_H_ */
