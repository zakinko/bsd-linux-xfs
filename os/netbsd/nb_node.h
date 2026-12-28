/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Mounts and vnodes.
 */

#ifndef _OS_NETBSD_NB_NODE_H_
#define _OS_NETBSD_NB_NODE_H_

#include "nb_impl.h"
#include "nb_xfs.h"

#include <sys/acl.h>
#include <sys/lockf.h>
#include <sys/mount.h>
#include <sys/vnode.h>

#include <miscfs/genfs/genfs.h>
#include <miscfs/genfs/genfs_node.h>

/* mnt_data */
struct os_mount {
	struct super_block	*sb;
	struct os_bdev		*bdev;
};

/* v_data.  genfs wants its part to be the first. */
struct nb_node {
	struct genfs_node	 gnode;
	struct inode		*ip;
	uint64_t		 ino;		/* the key in the vnode cache */
	struct lockf		*lockf;

	/* Read when somebody first asks.  acl stays NULL if there is none. */
	kmutex_t		 acllock;
	bool			 aclknown;
	struct acl		*acl;
};

static inline struct os_mount *
VFSTONB(struct mount *mp)
{

	return mp->mnt_data;
}

static inline struct nb_node *
VTONB(struct vnode *vp)
{

	return vp->v_data;
}

extern struct vfsops nb_vfsops;
extern const struct vnodeopv_desc nb_vnodeop_opv_desc;
extern const struct vnodeopv_desc nb_specop_opv_desc;
extern const struct vnodeopv_desc nb_fifoop_opv_desc;
extern int (**nb_vnodeop_p)(void *);
extern int (**nb_specop_p)(void *);
extern int (**nb_fifoop_p)(void *);

struct nb_node *nb_node_alloc(struct inode *);
void	 nb_node_free(struct nb_node *);

#endif /* _OS_NETBSD_NB_NODE_H_ */
