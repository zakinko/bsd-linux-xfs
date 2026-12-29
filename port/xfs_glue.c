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
#include "xfs_bmap.h"
#include "xfs_export.h"
#include "xfs_healthmon.h"
#include "xfs_icache.h"
#include "xfs_ioctl.h"
#include "xfs_inode_util.h"
#include "xfs_iomap.h"
#include "xfs_iops.h"
#include "xfs_trans.h"
#include "xport.h"

bool
xport_nocase(struct super_block *sb)
{
	return xfs_has_asciici(XFS_M(sb));
}

/*
 * Where the data of a file is.
 */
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

/* The map for data that goes over other data, with ILOCK held. */
static bool
overwrite_map(struct xfs_inode *ip, const struct xport_wb *wb, loff_t end,
    struct iomap *map)
{
	struct xfs_bmbt_irec rec;
	struct xfs_iext_cursor cur;

	if (xfs_need_iread_extents(&ip->i_df) || xfs_inode_has_cow_data(ip) ||
	    xfs_is_zoned_inode(ip) || end > ip->i_disk_size)
		return false;
	if (!xfs_iext_lookup_extent(ip, &ip->i_df,
	    XFS_B_TO_FSBT(ip->i_mount, wb->pos), &cur, &rec) ||
	    !xfs_bmap_is_written_extent(&rec))
		return false;
	if (xfs_bmbt_to_iomap(ip, map, &rec, 0, 0, 0) != 0)
		return false;
	return map->offset <= wb->pos &&
	    map->offset + map->length >= wb->pos + wb->len;
}

int
xport_writeback_nowait(struct inode *inode, struct xport_wb *wb)
{
	struct xfs_inode *ip = XFS_I(inode);
	loff_t end = min_t(loff_t, wb->pos + (loff_t)wb->len,
	    i_size_read(inode));
	struct iomap map;
	bool ok;

	if (!xport_wb_valid(inode, wb) || xfs_is_shutdown(ip->i_mount) ||
	    !xfs_ilock_nowait(ip, XFS_ILOCK_SHARED))
		return EAGAIN;
	ok = overwrite_map(ip, wb, end, &map);
	xfs_iunlock(ip, XFS_ILOCK_SHARED);

	/* The blocks stay the file's: the data is marked as being written. */
	return ok ? xport_wb_overwrite(inode, wb, &map, end) : EAGAIN;
}

/*
 * The flags of a file.
 */
#define GLUE_XFLAGS	(FS_XFLAG_IMMUTABLE | FS_XFLAG_APPEND | \
			 FS_XFLAG_NODUMP)

static u16
glue_diflags(u32 xflags)
{
	return ((xflags & FS_XFLAG_IMMUTABLE) ? XFS_DIFLAG_IMMUTABLE : 0) |
	    ((xflags & FS_XFLAG_APPEND) ? XFS_DIFLAG_APPEND : 0) |
	    ((xflags & FS_XFLAG_NODUMP) ? XFS_DIFLAG_NODUMP : 0);
}

/* Returns a negative errno. */
static int
glue_setflags(struct xfs_inode *ip, u16 set, u16 clear)
{
	struct xfs_mount *mp = ip->i_mount;
	struct xfs_trans *tp;
	int error;

	error = xfs_trans_alloc_inode(ip, &M_RES(mp)->tr_ichange, 0, 0, false,
	    &tp);
	if (error != 0)
		return error;
	ip->i_diflags = (ip->i_diflags & ~clear) | set;
	xfs_diflags_to_iflags(ip, false);
	xfs_trans_ichgtime(tp, ip, XFS_ICHGTIME_CHG);
	xfs_trans_log_inode(tp, ip, XFS_ILOG_CORE);
	if (xfs_has_wsync(mp))
		xfs_trans_set_sync(tp);
	error = xfs_trans_commit(tp);
	xfs_iunlock(ip, XFS_ILOCK_EXCL);
	return error;
}

int
xport_setflags(struct inode *inode, u32 set, u32 clear)
{
	int error;

	if (((set | clear) & ~GLUE_XFLAGS) != 0)
		return EINVAL;
	if (sb_rdonly(inode->i_sb))
		return EROFS;
	inode_lock(inode);
	error = glue_setflags(XFS_I(inode), glue_diflags(set),
	    glue_diflags(clear));
	inode_unlock(inode);
	return xport_errno_out(error);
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
long
xfs_file_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	return -ENOTTY;
}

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
