/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_STATFS_H_
#define _PORT_LINUX_STATFS_H_

#include <linux/types.h>

typedef struct { int val[2]; } __kernel_fsid_t;

struct kstatfs {
	long		 f_type;
	long		 f_bsize;
	u64		 f_blocks;
	u64		 f_bfree;
	u64		 f_bavail;
	u64		 f_files;
	u64		 f_ffree;
	__kernel_fsid_t	 f_fsid;
	long		 f_namelen;
	long		 f_frsize;
	long		 f_flags;
};

static inline __kernel_fsid_t
u64_to_fsid(u64 v)
{
	return (__kernel_fsid_t){ { (int)(u32)v, (int)(u32)(v >> 32) } };
}

#endif /* _PORT_LINUX_STATFS_H_ */
