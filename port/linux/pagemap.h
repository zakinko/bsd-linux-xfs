/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_PAGEMAP_H_
#define _PORT_LINUX_PAGEMAP_H_

/*
 * The cached data of a file.  Linux puts a struct address_space in front of
 * it; here that holds what XFS stores there and the lock XFS uses to keep page
 * faults out.  The data itself belongs to the system, see os_vfs.h.
 */

#include <linux/fs.h>
#include <linux/mm.h>

#define PAGECACHE_TAG_DIRTY	0
#define PAGECACHE_TAG_WRITEBACK	1

/* The first and last byte of a range, both included, as Linux has it. */
#define filemap_write_and_wait_range	xport_filemap_write_and_wait_range
#define invalidate_inode_pages2_range	xport_invalidate_inode_pages2_range
#define truncate_pagecache_range	xport_truncate_pagecache_range
#define truncate_setsize		xport_truncate_setsize
#define mapping_tagged			xport_mapping_tagged

int	 filemap_write_and_wait_range(struct address_space *, loff_t first,
	    loff_t last);
int	 invalidate_inode_pages2_range(struct address_space *, pgoff_t first,
	    pgoff_t last);
void	 truncate_pagecache_range(struct inode *, loff_t first, loff_t last);
void	 truncate_setsize(struct inode *, loff_t);
bool	 mapping_tagged(struct address_space *, int tag);

#define filemap_write_and_wait(m)	filemap_write_and_wait_range(m, 0, -1)
#define truncate_pagecache(ip, size)	truncate_pagecache_range(ip, size, -1)
#define file_write_and_wait_range(f, first, last)			\
	filemap_write_and_wait_range((f)->f_mapping, first, last)
#define filemap_range_needs_writeback(m, first, last)			\
	mapping_tagged(m, PAGECACHE_TAG_DIRTY)

/* Start to write the data, and do not wait.  It is a hint. */
#define filemap_flush			xport_filemap_flush
void	 filemap_flush(struct address_space *);

/*
 * Called when the last reference to the inode has gone.  The system took its
 * object away before that, and the data with it.
 */
#define truncate_inode_pages_final(m)	((void)(m))

#define mapping_set_folio_min_order(m, order)	((void)((m)->min_order = (order)))
#define mapping_set_stable_writes(m)	((void)((m)->stable_writes = true))
#define mapping_clear_stable_writes(m)	((void)((m)->stable_writes = false))
#define mapping_stable_writes(m)	((m)->stable_writes)
#define mapping_gfp_mask(m)		((m)->gfp_mask)
#define mapping_set_gfp_mask(m, g)	((void)((m)->gfp_mask = (g)))

/* The largest block of a file system; the system may cache in smaller pieces. */
#define mapping_max_folio_size_supported()	((size_t)65536)

#define filemap_invalidate_lock_two	xport_filemap_invalidate_lock_two
#define filemap_invalidate_unlock_two	xport_filemap_invalidate_unlock_two

void	 filemap_invalidate_lock_two(struct address_space *,
	    struct address_space *);
void	 filemap_invalidate_unlock_two(struct address_space *,
	    struct address_space *);

#define filemap_invalidate_lock(m)	down_write(&(m)->invalidate_lock)
#define filemap_invalidate_unlock(m)	up_write(&(m)->invalidate_lock)

#endif /* _PORT_LINUX_PAGEMAP_H_ */
