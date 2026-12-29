/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_IOMAP_H_
#define _PORT_LINUX_IOMAP_H_

/*
 * Where the data of a file is.  XFS answers in the form of a struct iomap: for
 * a position in the file, one run of bytes that is all of a kind.
 *
 * The code that moves the data belongs to the system.  It walks a range with
 * one of the functions XFS defines through DEFINE_IOMAP_ITER_NEXT:
 *
 *	struct iomap_iter it = { .inode = ip, .pos = pos, .len = len };
 *
 *	while ((error = xfs_read_iomap_next(&it)) > 0)
 *		it.processed = do_something(&it.iomap, it.pos,
 *		    iomap_length(&it));
 *
 * processed is the number of bytes dealt with from it.pos on, or a negative
 * errno, which ends the walk.  The function returns 0 at the end, a negative
 * errno, or 1 with the next map in place.  Leaving the loop early is only
 * allowed for reading; a writer has to let XFS see what became of the map.
 */

#include <linux/bio.h>
#include <linux/blk_types.h>
#include <linux/fs.h>
#include <linux/pagemap.h>
#include <linux/swap.h>
#include <linux/writeback.h>

/* type */
#define IOMAP_HOLE		0
#define IOMAP_DELALLOC		1	/* space is reserved, no address yet */
#define IOMAP_MAPPED		2
#define IOMAP_UNWRITTEN		3	/* has an address, reads as zeroes */
#define IOMAP_INLINE		4

#define IOMAP_NULL_ADDR		UINT64_MAX

/* flags of a map */
#define IOMAP_F_NEW		0x0001	/* just allocated, clear the rest */
#define IOMAP_F_DIRTY		0x0002	/* metadata to be written for fdatasync */
#define IOMAP_F_SHARED		0x0004	/* other files use the blocks too */
#define IOMAP_F_XATTR		0x0008
#define IOMAP_F_BOUNDARY	0x0010	/* do not merge I/O with what precedes */
#define IOMAP_F_ANON_WRITE	0x0020
#define IOMAP_F_ATOMIC_BIO	0x0040
#define IOMAP_F_INTEGRITY	0x0080

/* flags of a walk */
#define IOMAP_WRITE		0x0001
#define IOMAP_ZERO		0x0002
#define IOMAP_REPORT		0x0004	/* for lseek and the like */
#define IOMAP_FAULT		0x0008
#define IOMAP_DIRECT		0x0010	/* past the cache */
#define IOMAP_NOWAIT		0x0020
#define IOMAP_OVERWRITE_ONLY	0x0040
#define IOMAP_UNSHARE		0x0080
#define IOMAP_ATOMIC		0x0100
#define IOMAP_DAX		0

struct dax_device;
struct iomap_iter;

struct iomap {
	u64			 addr;		/* on bdev, in bytes */
	loff_t			 offset;	/* in the file */
	u64			 length;
	u16			 type;
	u16			 flags;
	struct block_device	*bdev;
	struct dax_device	*dax_dev;
	void			*private;
	u64			 validity_cookie;
};

struct iomap_iter {
	struct inode		*inode;
	loff_t			 pos;
	u64			 len;		/* what is left */
	s64			 processed;
	unsigned int		 flags;
	struct iomap		 iomap;
	struct iomap		 srcmap;	/* data to copy, or a hole */
	void			*private;
	bool			 mapped;	/* iomap is valid */
};

typedef int (*iomap_begin_t)(struct inode *, loff_t, loff_t, unsigned int,
    struct iomap *, struct iomap *);
typedef int (*iomap_end_t)(struct inode *, loff_t, loff_t, ssize_t,
    unsigned int, struct iomap *);
typedef int (*iomap_next_t)(struct iomap_iter *);

#define iomap_iter_step		xport_iomap_iter_step
int	 iomap_iter_step(struct iomap_iter *, iomap_begin_t, iomap_end_t);

typedef iomap_next_t iomap_iter_next_fn;

#define DECLARE_IOMAP_ITER_NEXT(name)					\
	int name(struct iomap_iter *)
#define DEFINE_IOMAP_ITER_NEXT_END(name, begin, end)			\
	int								\
	name(struct iomap_iter *it)					\
	{								\
		return iomap_iter_step(it, begin, end);			\
	}								\
	struct xport_iomap_dummy
#define DEFINE_IOMAP_ITER_NEXT(name, begin)				\
	DEFINE_IOMAP_ITER_NEXT_END(name, begin, NULL)

/* How far from pos the map reaches, within the range asked for. */
static inline u64
iomap_length(const struct iomap_iter *it)
{
	u64 end = it->iomap.offset + it->iomap.length;

	/*
	 * New space for a shared block may reach further than the blocks it
	 * is for; what follows them has to be looked at by itself.
	 */
	if (it->srcmap.type != IOMAP_HOLE &&
	    it->srcmap.offset + it->srcmap.length < end)
		end = it->srcmap.offset + it->srcmap.length;
	return end - it->pos < it->len ? end - it->pos : it->len;
}

/*
 * iomap_valid says whether a map obtained earlier, without a lock held since,
 * still describes the file.
 */
struct iomap_write_ops {
	bool	(*iomap_valid)(struct inode *, const struct iomap *);
};

/*
 * Changing data by way of the system's cache; see os_vfs.h.
 *
 * iomap_file_buffered_write	i_rwsem is held for writing
 * iomap_zero_range		and invalidate_lock too: zeroes are written
 *				where the file has data; holes, and space not
 *				written yet, are left as they are.
 * iomap_truncate_page		the same from pos to the end of its block
 * iomap_file_unshare		have shared blocks in the range written again
 * iomap_write_delalloc_release	give back what was reserved for a range,
 *				except where there is dirty data
 * iomap_page_mkwrite		a page is about to be written to by way of
 *				a mapping
 */
#define iomap_zero_range		xport_iomap_zero_range
#define iomap_truncate_page		xport_iomap_truncate_page
#define iomap_file_unshare		xport_iomap_file_unshare
#define iomap_fill_dirty_folios		xport_iomap_fill_dirty_folios
#define iomap_write_delalloc_release	xport_iomap_write_delalloc_release
#define iomap_file_buffered_write	xport_iomap_file_buffered_write
#define iomap_page_mkwrite		xport_iomap_page_mkwrite
#define iomap_seek_hole			xport_iomap_seek_hole
#define iomap_seek_data			xport_iomap_seek_data

int	 iomap_zero_range(struct inode *, loff_t, loff_t, bool *, iomap_next_t,
	    const struct iomap_write_ops *, void *);
int	 iomap_truncate_page(struct inode *, loff_t, bool *, iomap_next_t,
	    const struct iomap_write_ops *, void *);
int	 iomap_file_unshare(struct inode *, loff_t, loff_t, iomap_next_t,
	    const struct iomap_write_ops *);
ssize_t	 iomap_file_buffered_write(struct kiocb *, struct iov_iter *,
	    iomap_next_t, const struct iomap_write_ops *, void *);
vm_fault_t iomap_page_mkwrite(struct vm_fault *, iomap_next_t, void *);

/* The next hole or data from an offset on; -ENXIO at the end. */
loff_t	 iomap_seek_hole(struct inode *, loff_t, iomap_next_t);
loff_t	 iomap_seek_data(struct inode *, loff_t, iomap_next_t);

/*
 * XFS asks for the dirty data in a range before it says that there is nothing
 * to clear.  iomap_zero_range had it written back first, so there is none.
 */
static inline unsigned int
iomap_fill_dirty_folios(struct iomap_iter *it, loff_t *start, loff_t end,
    unsigned int *flags)
{
	*start = end;
	return 0;
}

void	 iomap_write_delalloc_release(struct inode *, loff_t, loff_t,
	    unsigned int, struct iomap *,
	    void (*)(struct inode *, loff_t, loff_t, struct iomap *));

/* The first byte past what was written, rounded up to a block. */
static inline loff_t
iomap_last_written_block(struct inode *ip, loff_t pos, ssize_t written)
{
	unsigned int bsize = i_blocksize(ip);

	if (written <= 0)
		return pos & ~((loff_t)bsize - 1);
	return (pos + written + bsize - 1) & ~((loff_t)bsize - 1);
}

/*
 * Writing back.  An ioend is one request for data that is contiguous in the
 * file and on the disk, and of a kind.  It ends with iomap_finish_ioends(),
 * perhaps after XFS has changed the map of the file, and the system is told
 * then about each piece of its data; see xport_writeback.
 */
#define IOMAP_IOEND_SHARED	0x0001
#define IOMAP_IOEND_UNWRITTEN	0x0002
#define IOMAP_IOEND_BOUNDARY	0x0004
#define IOMAP_IOEND_DIRECT	0x0008
#define IOMAP_IOEND_INTEGRITY	0	/* see bdev_has_integrity_csum */

#define XPORT_IOEND_PIECES	32

struct iomap_ioend {
	struct list_head	 io_list;	/* others merged into this */
	u16			 io_flags;
	bool			 io_reserve;	/* where it came from */
	unsigned int		 io_npieces;
	struct inode		*io_inode;
	size_t			 io_size;	/* not past the end of file */
	loff_t			 io_offset;
	sector_t		 io_sector;
	void			*io_private;
	unsigned int		 io_bvec_offset;
	struct bio		 io_bio;
	struct xport_wb		*io_wb[XPORT_IOEND_PIECES];
	struct bio_vec		 io_vecs[XPORT_IOEND_PIECES];
};

static inline struct iomap_ioend *
iomap_ioend_from_bio(struct bio *bio)
{
	return container_of(bio, struct iomap_ioend, io_bio);
}

struct iomap_writepage_ctx;

/*
 * writeback_range puts len bytes at pos, or less, into an ioend, and returns
 * how many it has dealt with.  writeback_submit sends the ioend, or ends it if
 * error is not 0.
 */
struct iomap_writeback_ops {
	ssize_t	(*writeback_range)(struct iomap_writepage_ctx *,
		    struct folio *, u64 pos, unsigned int len, u64 end_pos);
	int	(*writeback_submit)(struct iomap_writepage_ctx *, int error);
};

struct iomap_writepage_ctx {
	struct iomap			 iomap;
	struct inode			*inode;
	struct writeback_control	*wbc;
	const struct iomap_writeback_ops *ops;
	void				*wb_ctx;	/* the ioend */
};

#define iomap_writepages		xport_iomap_writepages
#define iomap_add_to_ioend		xport_iomap_add_to_ioend
#define iomap_ioend_writeback_submit	xport_iomap_ioend_writeback_submit
#define iomap_finish_ioends		xport_iomap_finish_ioends
#define iomap_sort_ioends		xport_iomap_sort_ioends
#define iomap_ioend_try_merge		xport_iomap_ioend_try_merge

int	 iomap_writepages(struct iomap_writepage_ctx *);
ssize_t	 iomap_add_to_ioend(struct iomap_writepage_ctx *, struct folio *,
	    loff_t pos, loff_t end_pos, unsigned int len);
int	 iomap_ioend_writeback_submit(struct iomap_writepage_ctx *, int error);
void	 iomap_finish_ioends(struct iomap_ioend *, int error);

/*
 * Order a list by offset; and take from its front what continues the ioend, to
 * be finished along with it.
 */
void	 iomap_sort_ioends(struct list_head *);
void	 iomap_ioend_try_merge(struct iomap_ioend *, struct list_head *);

/* For xport_init and xport_fini. */
int	 xport_ioend_start(void);
void	 xport_ioend_stop(void);

/*
 * Reading into the cache is the system's work, see xport_read_map.
 */
struct iomap_read_folio_ctx;

struct iomap_read_ops {
	int	(*read_folio_range)(const struct iomap_iter *,
		    struct iomap_read_folio_ctx *, size_t);
	void	(*submit_read)(const struct iomap_iter *,
		    struct iomap_read_folio_ctx *);
	struct bio_set	*bio_set;
};

struct readahead_control {
	struct address_space	*mapping;
};

struct iomap_read_folio_ctx {
	const struct iomap_read_ops	*ops;
	struct folio			*cur_folio;
	struct readahead_control	*rac;
	void				*read_ctx;
	loff_t				 read_ctx_file_offset;
};

#define iomap_ioend_bioset		(*(struct bio_set *)NULL)
#define iomap_bio_read_ops		(*(const struct iomap_read_ops *)NULL)
#define iomap_bio_read_folio_range	NULL
#define iomap_ioend_flags(map)		((void)(map), 0)
#define iomap_read_folio(next, ctx, private)	((void)(ctx))
#define iomap_readahead(next, ctx, private)	((void)(ctx))
#define iomap_bmap(m, block, next)	((void)(m), (sector_t)0)
#define iomap_swapfile_activate(sis, f, span, next)			\
	((void)(sis), (void)(f), (void)(span), -EOPNOTSUPP)
#define iomap_dirty_folio		NULL
#define iomap_release_folio		NULL
#define iomap_invalidate_folio		NULL
#define iomap_is_partially_uptodate	NULL
#define filemap_migrate_folio		NULL
#define generic_error_remove_folio	NULL
#define noop_dirty_folio		NULL

/* For data with checksums that the device keeps. */
#define iomap_ioend_integrity_verify(ioend)	((void)(ioend), 0)
#define iomap_bounce_read(ioend, align, submit)	((void)(ioend), (void)(submit))
#define iomap_bounce_read_end_io(ioend, bio, error)			\
	((void)(ioend), (void)(bio), (void)(error))
#define bio_prepare_reissue(bio, bdev)	((void)(bio))

static inline struct iomap_ioend *
iomap_init_ioend(struct inode *ip, struct bio *bio, loff_t pos, u16 flags)
{
	os_panic("iomap_init_ioend");
}

/*
 * I/O past the cache is not offered.  xport_write never sets IOCB_DIRECT.
 */
#define IOMAP_DIO_FORCE_WAIT		0x01
#define IOMAP_DIO_OVERWRITE_ONLY	0x02
#define IOMAP_DIO_FSBLOCK_ALIGNED	0x04
#define IOMAP_DIO_BOUNCE		0x08
#define IOMAP_DIO_UNWRITTEN		0x10
#define IOMAP_DIO_COW			0x20

struct iomap_dio_ops {
	int		(*end_io)(struct kiocb *, ssize_t, int, unsigned int);
	void		(*submit_io)(const struct iomap_iter *, struct bio *,
			    loff_t);
	struct bio_set	*bio_set;
};

static inline ssize_t
iomap_dio_rw(struct kiocb *iocb, struct iov_iter *iter, iomap_next_t next,
    const struct iomap_dio_ops *ops, unsigned int flags, void *private,
    size_t done_before)
{
	return -EOPNOTSUPP;
}

#define iomap_dio_read_simple(iocb, iter, begin)			\
	((void)(iocb), (void)(iter), (ssize_t)-ENOTBLK)

/* CONFIG_FS_DAX is off, and IS_DAX() false, so these are never reached. */
#define dax_zero_range(ip, pos, len, did, next)				\
	((void)(pos), (void)(len), (void)(did), -EOPNOTSUPP)
#define dax_truncate_page(ip, pos, did, next)				\
	((void)(pos), (void)(did), -EOPNOTSUPP)

/* The system reports extents by itself, with xfs_seek_iomap_next. */
#define iomap_fiemap(ip, fi, start, len, next)				\
	((void)(fi), (void)(start), (void)(len), -EOPNOTSUPP)

#endif /* _PORT_LINUX_IOMAP_H_ */
