/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FS_CONTEXT_H_
#define _PORT_LINUX_FS_CONTEXT_H_

/*
 * What is known about a mount while it is being set up or changed.
 */

#include <linux/fs.h>

struct fs_parameter;

struct fs_context_operations {
	void	(*free)(struct fs_context *);
	int	(*parse_param)(struct fs_context *, struct fs_parameter *);
	int	(*get_tree)(struct fs_context *);
	int	(*reconfigure)(struct fs_context *);
};

struct fs_context {
	const struct fs_context_operations *ops;
	struct file_system_type	*fs_type;
	void			*s_fs_info;	/* until the mount has it */
	struct dentry		*root;
	unsigned int		 sb_flags;
	struct os_bdev		*bdev;
	dev_t			 dev;
	struct os_mount		*mnt;
};

#define get_tree_bdev		xport_get_tree_bdev

int	 get_tree_bdev(struct fs_context *,
	    int (*fill)(struct super_block *, struct fs_context *));

#endif /* _PORT_LINUX_FS_CONTEXT_H_ */
