/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_ERRNO_H_
#define _PORT_LINUX_ERRNO_H_

/*
 * The C library of a Linux host gets its errno values from a header of this
 * name, and has to find that one too.
 */
#ifdef __has_include_next
#if __has_include_next(<linux/errno.h>)
#include_next <linux/errno.h>
#endif
#endif
#include "os.h"

/*
 * The numbers are the system's.  For those that not every system has, a
 * private one that no system uses stands in, because XFS compares them and
 * has to tell them apart.  They must not get out: whatever goes back to the
 * system passes through xport_errno_out.
 */
#ifndef EFSCORRUPTED
#define EFSCORRUPTED	990	/* metadata is damaged */
#endif
#ifndef EFSBADCRC
#define EFSBADCRC	991	/* a checksum does not match */
#endif
#ifndef ENODATA
#define ENODATA	992	/* no such attribute */
#endif
#ifndef ENOTBLK
#define ENOTBLK	993	/* not a block device */
#endif
#ifndef ENOLINK
#define ENOLINK	994	/* the link is severed */
#endif
#ifndef ENOSR
#define ENOSR	995	/* out of stream resources */
#endif

/*
 * XFS has its own idea of ENOATTR, which it makes the same as ENODATA.
 */
enum {
#ifdef ENOATTR
	XPORT_OS_ENOATTR = ENOATTR
#else
	XPORT_OS_ENOATTR = ENODATA
#endif
};
#undef ENOATTR

/*
 * Turn what xfs/ returns, zero or a negative errno, into zero or a positive
 * errno that the system knows.
 */
int	xport_errno_out(int error);

#endif /* _PORT_LINUX_ERRNO_H_ */
