/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The configuration of XFS.  The compiler reads this before every file of xfs/
 * and port/ (-include).
 *
 * What is not here is off: CONFIG_XFS_RT (realtime and zoned devices),
 * _ONLINE_SCRUB, _ONLINE_REPAIR and what they need (_DRAIN_INTENTS,
 * _LIVE_HOOKS, _MEMORY_BUFS, _BTREE_IN_MEM), _SUPPORT_V4, _QUOTA, _POSIX_ACL,
 * and Linux's CONFIG_FS_DAX, _COMPAT, _PROC_FS, _SYSCTL, _LOCKDEP.
 *
 * With _QUOTA off a file system that has quotas can be mounted read only
 * without harm; writing would leave the counts stale, which XFS notes in the
 * superblock so that they are counted again.
 *
 * XFS_DEBUG=1 on the command line of make turns the assertions on.
 */

#ifndef _PORT_CONFIG_H_
#define _PORT_CONFIG_H_

#define __KERNEL__			1

#define CONFIG_XFS_FS			1
#define CONFIG_XFS_SUPPORT_ASCII_CI	1

#ifdef XPORT_XFS_DEBUG
#define CONFIG_XFS_DEBUG		1
#define CONFIG_XFS_ASSERT_FATAL		1
#endif

#include <linux/kconfig.h>

#endif /* _PORT_CONFIG_H_ */
