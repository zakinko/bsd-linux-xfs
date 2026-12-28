/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_IVERSION_H_
#define _PORT_LINUX_IVERSION_H_

/*
 * The change counter of a file.  Bit 0 of the stored value says that somebody
 * has looked at it since it was last raised; as long as nobody has, there is
 * no need to raise it and so no need to log the inode.
 */

#include <linux/fs.h>

#define XPORT_IVERSION_SEEN	1ULL

static inline void
inode_set_iversion(struct inode *ip, u64 v)
{
	atomic64_set(&ip->i_version, v << 1);
}

static inline void
inode_set_iversion_queried(struct inode *ip, u64 v)
{
	atomic64_set(&ip->i_version, (v << 1) | XPORT_IVERSION_SEEN);
}

static inline u64
inode_peek_iversion(const struct inode *ip)
{
	return (u64)atomic64_read(&ip->i_version) >> 1;
}

/* For the system, when it hands the counter to somebody (NFS). */
#define inode_query_iversion		xport_inode_query_iversion
#define inode_maybe_inc_iversion	xport_inode_maybe_inc_iversion

u64	 inode_query_iversion(struct inode *);
bool	 inode_maybe_inc_iversion(struct inode *, bool force);

#endif /* _PORT_LINUX_IVERSION_H_ */
