/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_DEBUGFS_H_
#define _PORT_LINUX_DEBUGFS_H_

#include <linux/dcache.h>

/* CONFIG_DEBUG_FS is off.  XFS takes the error for "not there". */
#define debugfs_create_dir(name, parent)				\
	((void)(name), (void)(parent), (struct dentry *)ERR_PTR(-ENODEV))
#define debugfs_remove(d)	((void)(d))

#endif /* _PORT_LINUX_DEBUGFS_H_ */
