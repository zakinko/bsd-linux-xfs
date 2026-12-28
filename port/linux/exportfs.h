/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_EXPORTFS_H_
#define _PORT_LINUX_EXPORTFS_H_

#include <linux/fs.h>

/* NFS export is not wired up; the system looks files up by number itself. */
struct export_operations {
	int	 dummy;
};

#endif /* _PORT_LINUX_EXPORTFS_H_ */
