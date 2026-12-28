/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FILE_H_
#define _PORT_LINUX_FILE_H_

#include <linux/fs.h>

/*
 * A block device XFS has opened.  Linux wraps it in a file.
 */
#define fs_bdev_file_open_by_path	xport_bdev_file_open
#define fs_bdev_file_release		xport_bdev_file_release

struct file *fs_bdev_file_open_by_path(const char *path, unsigned int mode,
	    void *holder, void *sb);
void	 fs_bdev_file_release(struct file *, struct super_block *);

static inline struct block_device *
file_bdev(const struct file *f)
{
	return f->f_bdev;
}

typedef unsigned int blk_mode_t;

#define sb_open_mode(flags)						\
	(((flags) & SB_RDONLY) ? FMODE_READ : FMODE_READ | FMODE_WRITE)

#endif /* _PORT_LINUX_FILE_H_ */
