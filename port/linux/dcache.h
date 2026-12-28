/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_DCACHE_H_
#define _PORT_LINUX_DCACHE_H_

/*
 * A dentry here is only the argument of a directory operation: a name, the
 * directory it is in and, when there is one, the file.  The caller keeps it
 * on its stack.  It is not in a cache and has no reference count; what the
 * operation leaves in d_inode is a reference that belongs to the caller.
 */

#include <linux/err.h>
#include <linux/types.h>

struct inode;
struct super_block;

struct qstr {
	const unsigned char	*name;
	u32			 len;
};

struct dentry {
	struct inode		*d_inode;
	struct dentry		*d_parent;
	struct super_block	*d_sb;
	struct qstr		 d_name;
};

struct vfsmount;

struct path {
	struct vfsmount		*mnt;
	struct dentry		*dentry;
};

static inline struct inode *
d_inode(const struct dentry *d)
{
	return d->d_inode;
}

static inline void
d_instantiate(struct dentry *d, struct inode *ip)
{
	d->d_inode = ip;
}

/* ip may be NULL, or an error. */
static inline struct dentry *
d_splice_alias(struct inode *ip, struct dentry *d)
{
	if (IS_ERR(ip))
		return ERR_CAST(ip);
	d->d_inode = ip;
	return NULL;
}

/* The caller has no use for the name as the disk spells it. */
static inline struct dentry *
d_add_ci(struct dentry *d, struct inode *ip, struct qstr *name)
{
	return d_splice_alias(ip, d);
}

/* No name is cached, so none can go stale. */
#define d_invalidate(d)		((void)(d))

/*
 * A file does not know its names.  XFS asks only to place the data of files
 * in one directory together (the filestreams option), and copes with NULL.
 */
#define d_find_alias(ip)	((void)(ip), (struct dentry *)NULL)
#define dget_parent(d)		((d)->d_parent)
#define dput(d)			((void)(d))

#endif /* _PORT_LINUX_DCACHE_H_ */
