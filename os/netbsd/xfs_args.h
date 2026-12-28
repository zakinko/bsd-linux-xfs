/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What mount(2) wants for XFS.
 */

#ifndef _OS_NETBSD_XFS_ARGS_H_
#define _OS_NETBSD_XFS_ARGS_H_

#define MOUNT_XFS	"xfs"

struct xfs_args {
	char	*fspec;		/* the block device */
	char	*options;	/* as for Linux, "norecovery,..."; or NULL */
};

#endif /* _OS_NETBSD_XFS_ARGS_H_ */
