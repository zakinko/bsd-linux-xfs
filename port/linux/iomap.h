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

#include <linux/blk_types.h>
#include <linux/fs.h>
#include <linux/pagemap.h>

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
	u64 n = it->iomap.offset + it->iomap.length - it->pos;

	return n < it->len ? n : it->len;
}

/*
 * iomap_valid says whether a map obtained earlier, without a lock held since,
 * still describes the file.
 */
struct iomap_write_ops {
	bool	(*iomap_valid)(struct inode *, const struct iomap *);
};

/*
 * Changing data by way of the cache.  These belong to the stage of the port
 * that writes files, and panic until then.  A mount that is read only does not
 * get here.
 */
#define iomap_zero_range		xport_iomap_zero_range
#define iomap_truncate_page		xport_iomap_truncate_page
#define iomap_file_unshare		xport_iomap_file_unshare
#define iomap_fill_dirty_folios		xport_iomap_fill_dirty_folios
#define iomap_write_delalloc_release	xport_iomap_write_delalloc_release

int	 iomap_zero_range(struct inode *, loff_t, loff_t, bool *, iomap_next_t,
	    const struct iomap_write_ops *, void *);
int	 iomap_truncate_page(struct inode *, loff_t, bool *, iomap_next_t,
	    const struct iomap_write_ops *, void *);
int	 iomap_file_unshare(struct inode *, loff_t, loff_t, iomap_next_t,
	    const struct iomap_write_ops *);
unsigned int iomap_fill_dirty_folios(struct iomap_iter *, loff_t *, loff_t,
	    unsigned int *);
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

/* CONFIG_FS_DAX is off, and IS_DAX() false, so these are never reached. */
#define dax_zero_range(ip, pos, len, did, next)				\
	((void)(pos), (void)(len), (void)(did), -EOPNOTSUPP)
#define dax_truncate_page(ip, pos, did, next)				\
	((void)(pos), (void)(did), -EOPNOTSUPP)

/* The system reports extents by itself, with xfs_seek_iomap_next. */
#define iomap_fiemap(ip, fi, start, len, next)				\
	((void)(fi), (void)(start), (void)(len), -EOPNOTSUPP)

#endif /* _PORT_LINUX_IOMAP_H_ */
