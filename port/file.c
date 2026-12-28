/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Operations on files, put into the words of the system.
 */

#include <linux/err.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/kernel.h>
#include <linux/limits.h>
#include <linux/slab.h>

#include "xport.h"

static void
dentry_of(struct dentry *d, struct inode *ip)
{
	memset(d, 0, sizeof(*d));
	d->d_inode = ip;
	d->d_sb = ip->i_sb;
}

int
xport_lookup(struct inode *dir, const char *name, size_t len,
    struct inode **ipp)
{
	struct dentry parent, d, *res;

	if (len == 0)
		return EINVAL;
	if (len > NAME_MAX)
		return ENAMETOOLONG;
	if (!S_ISDIR(dir->i_mode))
		return ENOTDIR;

	dentry_of(&parent, dir);
	memset(&d, 0, sizeof(d));
	d.d_parent = &parent;
	d.d_sb = dir->i_sb;
	d.d_name.name = (const unsigned char *)name;
	d.d_name.len = len;

	inode_lock_shared(dir);
	res = dir->i_op->lookup(dir, &d, 0);
	inode_unlock_shared(dir);
	if (IS_ERR(res))
		return xport_errno_out(PTR_ERR(res));
	if (d.d_inode == NULL)
		return ENOENT;
	*ipp = d.d_inode;
	return 0;
}

int
xport_readdir(struct inode *dir, struct dir_context *ctx)
{
	int error;

	if (!S_ISDIR(dir->i_mode))
		return ENOTDIR;
	inode_lock_shared(dir);
	error = dir->i_fop->readdir(dir, ctx);
	inode_unlock_shared(dir);
	return xport_errno_out(error);
}

int
xport_getattr(struct inode *ip, struct kstat *st)
{
	struct dentry d;
	struct path path;

	dentry_of(&d, ip);
	path.mnt = NULL;
	path.dentry = &d;
	memset(st, 0, sizeof(*st));
	return xport_errno_out(ip->i_op->getattr(&nop_mnt_idmap, &path, st,
	    STATX_BASIC_STATS | STATX_BTIME, 0));
}

int
xport_readlink(struct inode *ip, char **targetp)
{
	struct delayed_call done;
	struct dentry d;
	const char *target;

	if (!S_ISLNK(ip->i_mode))
		return EINVAL;
	dentry_of(&d, ip);
	memset(&done, 0, sizeof(done));
	target = ip->i_op->get_link(&d, ip, &done);
	if (IS_ERR(target))
		return xport_errno_out(PTR_ERR(target));
	*targetp = kstrdup(target, GFP_KERNEL);
	do_delayed_call(&done);
	return *targetp == NULL ? ENOMEM : 0;
}

/*
 * The handler for a name, and the name without the prefix.
 */
static const struct xattr_handler *
find_handler(struct super_block *sb, const char **namep)
{
	const struct xattr_handler * const *hp;
	size_t len;

	for (hp = sb->s_xattr; *hp != NULL; hp++) {
		len = strlen((*hp)->prefix);
		if (strncmp(*namep, (*hp)->prefix, len) == 0 &&
		    (*namep)[len] != '\0') {
			*namep += len;
			return *hp;
		}
	}
	return NULL;
}

/* n is a length or a negative errno; space is what the caller offered. */
static int
xattr_result(ssize_t n, size_t *size)
{
	if (n < 0)
		return xport_errno_out(n);
	*size = n;
	return 0;
}

int
xport_getxattr(struct inode *ip, const char *name, void *buf, size_t *size)
{
	const struct xattr_handler *h = find_handler(ip->i_sb, &name);
	struct dentry d;

	if (h == NULL)
		return EOPNOTSUPP;
	dentry_of(&d, ip);
	return xattr_result(h->get(h, &d, ip, name, buf, *size), size);
}

int
xport_listxattr(struct inode *ip, char *buf, size_t *size)
{
	struct dentry d;

	dentry_of(&d, ip);
	return xattr_result(ip->i_op->listxattr(&d, buf, *size), size);
}
