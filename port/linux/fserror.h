/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FSERROR_H_
#define _PORT_LINUX_FSERROR_H_

/*
 * Linux tells interested processes about errors in a file system.  The errors
 * reach the log by way of xfs_message.c in any case; there is nobody else to
 * tell here.
 */

#include <linux/fs.h>

#define fserror_report_metadata(sb, error, gfp)		((void)(sb))
#define fserror_report_file_metadata(ip, error, gfp)	((void)(ip))
#define fserror_report_shutdown(sb, gfp)		((void)(sb))

enum fserror_type {
	FSERR_METADATA
};

struct fserror_event {
	struct inode		*inode;
	enum fserror_type	 type;
};

#endif /* _PORT_LINUX_FSERROR_H_ */
