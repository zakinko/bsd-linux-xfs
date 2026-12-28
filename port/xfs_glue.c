/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What the files of xfs/ that are compiled expect from those that are not.
 * See FILES.md for which these are.
 */

#include "xfs_platform.h"
#include "xfs_shared.h"
#include "xfs_format.h"
#include "xfs_log_format.h"
#include "xfs_trans_resv.h"
#include "xfs_mount.h"
#include "xfs_inode.h"
#include "xfs_aops.h"
#include "xfs_dir2.h"
#include "xfs_dir2_priv.h"
#include "xfs_export.h"
#include "xfs_file.h"
#include "xfs_healthmon.h"
#include "xfs_icache.h"
#include "xfs_ioctl.h"
#include "xfs_iomap.h"
#include "xport.h"

/*
 * xfs_file.c, xfs_aops.c: data of files.  The system moves it, by way of the
 * functions in xfs_iomap.h.
 */
#define READDIR_BUFSIZE	32768	/* a guess at what one call will want */

static int
glue_readdir(struct inode *dir, struct dir_context *ctx)
{
	struct xfs_inode *dp = XFS_I(dir);

	return xfs_readdir(NULL, dp, ctx,
	    min_t(loff_t, READDIR_BUFSIZE, dp->i_disk_size));
}

/* The work of ip->i_ioend_work, which only the files left out would start. */
void
xfs_end_io(struct work_struct *work)
{
	os_panic("xfs_end_io");
}

const struct file_operations xfs_file_operations;
const struct file_operations xfs_dir_file_operations = {
	.readdir	= glue_readdir
};
const struct address_space_operations xfs_address_space_operations;
const struct address_space_operations xfs_dax_aops;

int
xport_read_map(struct inode *ip, loff_t pos, u64 len, struct iomap *map)
{
	struct iomap_iter it = {
		.inode	= ip,
		.pos	= pos,
		.len	= len
	};
	int error;

	if (!S_ISREG(ip->i_mode) || pos < 0 || len == 0 ||
	    len > (u64)(INT64_MAX - pos))
		return EINVAL;
	error = xfs_read_iomap_next(&it);
	if (error <= 0)
		return error == 0 ? EIO : xport_errno_out(error);
	*map = it.iomap;
	return 0;
}

/*
 * xfs_export.c: files by number, for a file server.
 */
const struct export_operations xfs_export_operations;

/* May the system have this file?  A quota file, for one, is not for it. */
static int
glue_check_inode(struct xfs_inode *ip)
{
	if (xfs_is_internal_inode(ip))
		return -ESTALE;
	if (!xfs_inode_unlinked_incomplete(ip))
		return 0;
	return xfs_inode_reload_unlinked(ip);
}

int
xport_iget(struct super_block *sb, u64 ino, struct inode **ipp)
{
	struct xfs_inode *ip;
	int error;

	if (ino == 0)
		return ESTALE;
	error = xfs_iget(XFS_M(sb), NULL, ino, XFS_IGET_UNTRUSTED, 0, &ip);
	/* What is not an inode on the disk looks like any of these. */
	if (error == -EINVAL || error == -ENOENT)
		return ESTALE;
	if (error != 0)
		return xport_errno_out(error);
	error = glue_check_inode(ip);
	if (error != 0) {
		xfs_irele(ip);
		return xport_errno_out(error);
	}
	*ipp = VFS_I(ip);
	return 0;
}

/*
 * xfs_ioctl.c
 */
int
xfs_fileattr_get(struct dentry *d, struct file_kattr *fa)
{
	return -EOPNOTSUPP;
}

int
xfs_fileattr_set(const struct mnt_idmap *m, struct dentry *d,
    struct file_kattr *fa)
{
	return -EOPNOTSUPP;
}

/*
 * xfs_healthmon.c: tells a daemon about damage.  There is no way to become
 * one, so nobody listens.  The log has the messages all the same.
 */
void
xfs_healthmon_unmount(struct xfs_mount *mp)
{
}

void
xfs_healthmon_report_fs(struct xfs_mount *mp, enum xfs_healthmon_type type,
    unsigned int old_mask, unsigned int new_mask)
{
}

void
xfs_healthmon_report_group(struct xfs_group *xg, enum xfs_healthmon_type type,
    unsigned int old_mask, unsigned int new_mask)
{
}

void
xfs_healthmon_report_inode(struct xfs_inode *ip, enum xfs_healthmon_type type,
    unsigned int old_mask, unsigned int new_mask)
{
}

void
xfs_healthmon_report_shutdown(struct xfs_mount *mp, uint32_t flags)
{
}

void
xfs_healthmon_report_media(struct xfs_mount *mp, enum xfs_device dev,
    xfs_daddr_t daddr, uint64_t bbcount)
{
}

void
xfs_healthmon_report_file_ioerror(struct xfs_inode *ip,
    const struct fserror_event *ev)
{
}
