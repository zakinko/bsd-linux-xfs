/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_BLK_TYPES_H_
#define _PORT_LINUX_BLK_TYPES_H_

#include <linux/types.h>
#include "os_block.h"

struct bio;
struct bio_set;
struct file;
struct super_block;

typedef u32 blk_opf_t;

/* 0, or a positive errno as the system reported it. */
typedef int blk_status_t;

#define BLK_STS_OK		0
#define BLK_STS_IOERR		EIO
#define blk_status_to_errno(s)	(-(s))
#define errno_to_blk_status(e)	(-(e))

/* The operation is in the low bits of the flags word. */
enum req_op {
	REQ_OP_READ,
	REQ_OP_WRITE,
	REQ_OP_FLUSH,
	REQ_OP_DISCARD
};

#define REQ_OP_MASK	0xffU
#define REQ_SYNC	0x0100U		/* hints */
#define REQ_META	0x0200U
#define REQ_IDLE	0x0400U
#define REQ_RAHEAD	0x0800U
#define REQ_FUA		0x1000U
#define REQ_PREFLUSH	0x2000U

struct gendisk;

struct block_device {
	struct os_bdev	*bd_os;
	dev_t		 bd_dev;
	struct gendisk	*bd_disk;
	bool		 bd_owned;	/* opened by us */
};

#endif /* _PORT_LINUX_BLK_TYPES_H_ */
