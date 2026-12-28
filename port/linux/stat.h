/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_STAT_H_
#define _PORT_LINUX_STAT_H_

/*
 * File modes have the same values on disk and in every system this is meant
 * for; a system header may have defined them already.
 */

#include <linux/time64.h>
#include <linux/types.h>
#include <linux/uidgid.h>

#ifndef S_IFMT
#define S_IFMT		0170000
#define S_IFSOCK	0140000
#define S_IFLNK		0120000
#define S_IFREG		0100000
#define S_IFBLK		0060000
#define S_IFDIR		0040000
#define S_IFCHR		0020000
#define S_IFIFO		0010000
#define S_ISUID		0004000
#define S_ISGID		0002000
#define S_ISVTX		0001000
#define S_IXGRP		0000010
#endif
#ifndef S_ISREG
#define S_ISLNK(m)	(((m) & S_IFMT) == S_IFLNK)
#define S_ISREG(m)	(((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m)	(((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m)	(((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)	(((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m)	(((m) & S_IFMT) == S_IFIFO)
#define S_ISSOCK(m)	(((m) & S_IFMT) == S_IFSOCK)
#endif
#define S_IRUGO		0444
#ifndef S_IWUSR
#define S_IWUSR		0200
#endif
#define S_IRWXUGO	0777

/* What s_op and i_op->getattr are asked for, and say they gave. */
#define STATX_BASIC_STATS	0x07ffU
#define STATX_MTIME		0x0040U
#define STATX_CTIME		0x0080U
#define STATX_BTIME		0x0800U
#define STATX_CHANGE_COOKIE	0x40000000U
#define STATX_DIOALIGN		0x2000U
#define STATX_WRITE_ATOMIC	0x10000U
#define STATX_DIO_READ_ALIGN	0x20000U

#define STATX_ATTR_IMMUTABLE	0x10
#define STATX_ATTR_APPEND	0x20
#define STATX_ATTR_NODUMP	0x40

struct kstat {
	u32			 result_mask;
	umode_t			 mode;
	unsigned int		 nlink;
	uint32_t		 blksize;
	u64			 attributes;
	u64			 attributes_mask;
	u64			 ino;
	dev_t			 dev;
	dev_t			 rdev;
	kuid_t			 uid;
	kgid_t			 gid;
	loff_t			 size;
	struct timespec64	 atime;
	struct timespec64	 mtime;
	struct timespec64	 ctime;
	struct timespec64	 btime;
	u64			 blocks;
	u64			 change_cookie;
	u32			 dio_mem_align;
	u32			 dio_offset_align;
	u32			 dio_read_offset_align;
	u32			 atomic_write_unit_min;
	u32			 atomic_write_unit_max;
	u32			 atomic_write_unit_max_opt;
};

#endif /* _PORT_LINUX_STAT_H_ */
