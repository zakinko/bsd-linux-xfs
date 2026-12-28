# SPDX-License-Identifier: BSD-2-Clause
#
# The files that make up XFS, for every operating system.  Only plain
# assignments, so that both GNU make and the BSD makes can include this.
# port/FILES.md says why a file of xfs/ is not here.

XFS_LIBXFS_SRCS= \
	xfs_group.c xfs_ag.c xfs_ag_resv.c xfs_alloc.c xfs_alloc_btree.c \
	xfs_attr.c xfs_attr_leaf.c xfs_attr_remote.c xfs_bit.c xfs_bmap.c \
	xfs_bmap_btree.c xfs_btree.c xfs_btree_staging.c xfs_da_btree.c \
	xfs_defer.c xfs_dir2.c xfs_dir2_block.c xfs_dir2_data.c \
	xfs_dir2_leaf.c xfs_dir2_node.c xfs_dir2_sf.c xfs_dquot_buf.c \
	xfs_exchmaps.c xfs_ialloc.c xfs_ialloc_btree.c xfs_iext_tree.c \
	xfs_inode_fork.c xfs_inode_buf.c xfs_inode_util.c xfs_log_rlimit.c \
	xfs_metadir.c xfs_metafile.c xfs_parent.c xfs_rmap.c \
	xfs_rmap_btree.c xfs_refcount.c xfs_refcount_btree.c \
	xfs_rtrefcount_btree.c xfs_rtrmap_btree.c xfs_sb.c \
	xfs_symlink_remote.c xfs_trans_inode.c xfs_trans_resv.c \
	xfs_trans_space.c xfs_types.c

XFS_CORE_SRCS= \
	xfs_aops.c xfs_attr_inactive.c xfs_attr_item.c xfs_attr_list.c xfs_bio_io.c \
	xfs_bmap_item.c xfs_bmap_util.c xfs_buf.c xfs_buf_item.c \
	xfs_buf_item_recover.c xfs_dahash_test.c xfs_dir2_readdir.c xfs_discard.c \
	xfs_dquot_item_recover.c xfs_error.c xfs_exchmaps_item.c \
	xfs_exchrange.c xfs_extent_busy.c xfs_extfree_item.c \
	xfs_file.c xfs_filestream.c xfs_fsops.c xfs_globals.c xfs_health.c \
	xfs_icache.c xfs_icreate_item.c xfs_inode.c xfs_inode_item.c \
	xfs_inode_item_recover.c xfs_ioend.c xfs_iomap.c xfs_iops.c xfs_itable.c \
	xfs_iunlink_item.c xfs_iwalk.c xfs_log.c xfs_log_cil.c \
	xfs_log_recover.c xfs_message.c xfs_mount.c xfs_mru_cache.c \
	xfs_pwork.c xfs_refcount_item.c xfs_reflink.c xfs_rmap_item.c \
	xfs_stats.c xfs_super.c xfs_symlink.c xfs_sysfs.c xfs_trans.c \
	xfs_trans_ail.c xfs_trans_buf.c xfs_xattr.c

# The file system side of port/; data.mk and sync.mk have the rest.  Both
# xfs_glue.c and the files of xfs/ need xfs/ and xfs/libxfs to include from.
PORT_FS_SRCS= \
	bio.c file.c ioend.c iomap.c kobject.c names.c super.c vfs.c xfs_glue.c
