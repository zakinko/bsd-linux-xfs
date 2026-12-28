# Which files of xfs/ are built, and why

`port/files.mk` is the list; every system builds the same one. This says why
the others are not on it, and what stands in for them. `port/xfs_glue.c` has
the functions the built files expect from the others.

As much as possible is Linux's own code, unchanged. That includes files with a
good deal of VFS in them: `xfs_super.c` (mount options, mount, unmount, freeze),
`xfs_iops.c` (operations on names and attributes), `xfs_xattr.c` and
`xfs_iomap.c` (where the data of a file is). `port/linux/fs.h` is cut to
what they use, so that is cheaper than writing them again, and what they check
stays checked. `xfs_sysfs.c` is needed because it sets how often failed
writes of metadata are tried again.

## Data of files

| File | Instead |
|---|---|
| `xfs_file.c`, `xfs_aops.c`, `xfs_ioend.c` | The system's page cache moves the data. It asks where the data is through `xfs_iomap.h` |
| `xfs_pnfs.c` | Layouts for NFS clients; not offered |

Reading works that way. Writing will need the part of `xfs_file.c` and
`xfs_aops.c` that is not about Linux's folios: converting delayed allocations,
unwritten extents after I/O, the size on disk.

## Ways in from programs

| File | Instead |
|---|---|
| `xfs_ioctl.c`, `xfs_ioctl32.c`, `xfs_handle.c`, `xfs_fsmap.c`, `xfs_verify_media.c` | Linux ioctls; not offered yet. Changing `FS_XFLAG_*` flags fails with `EOPNOTSUPP` |
| `xfs_export.c` | File handles are made differently everywhere; the system needs `xfs_iget` and the generation number |
| `xfs_healthmon.c` | Tells a daemon about damage; without the ioctl nobody can listen |
| `xfs_sysctl.c` | The values are in `xfs_globals.c`; the system may offer `xfs_params` its own way |

## Features that are off

| File | Reason |
|---|---|
| `xfs_qm*.c`, `xfs_dquot.c`, `xfs_dquot_item.c`, `xfs_trans_dquot.c`, `xfs_quotaops.c` | Quota is for later. `xfs_dquot_item_recover.c` is built, as in Linux: a log may hold quota records |
| `xfs_acl.c` | POSIX ACLs are for later. The attributes themselves can be read |
| `xfs_rtalloc.c`, `xfs_zone_*.c`, `libxfs/xfs_rtbitmap.c`, `libxfs/xfs_rtgroup.c`, `libxfs/xfs_zones.c` | Realtime and zoned devices. XFS refuses to mount a file system that has one |
| `scrub/`, `xfs_drain.c`, `xfs_hooks.c`, `xfs_buf_mem.c`, `libxfs/xfs_btree_mem.c` | Online check and repair |
| `xfs_notify_failure.c` | Memory that is storage |
| `xfs_trace.c`, `xfs_dahash_test.c` | Trace points compile to nothing; the test is for the debug build of Linux |
