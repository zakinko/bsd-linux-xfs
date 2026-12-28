/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FILEATTR_H_
#define _PORT_LINUX_FILEATTR_H_

#include <linux/types.h>

/* The FS_XFLAG_* flags of a file and what goes with them. */
struct file_kattr {
	u32	 fsx_xflags;
	u32	 fsx_extsize;
	u32	 fsx_nextents;
	u32	 fsx_projid;
	u32	 fsx_cowextsize;
};

#endif /* _PORT_LINUX_FILEATTR_H_ */
