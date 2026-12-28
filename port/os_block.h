/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Block devices, as XFS needs them.  See os.h for the words used here.
 */

#ifndef _PORT_OS_BLOCK_H_
#define _PORT_OS_BLOCK_H_

#include "os.h"

struct os_bdev;		/* belongs to os/<name> */

#define OS_IO_READ	0
#define OS_IO_WRITE	1
#define OS_IO_FLUSH	2	/* no data: empty the write cache */
#define OS_IO_DISCARD	3	/* no data: the range is no longer in use */

#define OS_IOF_PREFLUSH	0x01	/* empty the write cache first */
#define OS_IOF_FUA	0x02	/* done means on stable storage */
#define OS_IOF_META	0x04	/* a hint */

/*
 * One request.  Offset and length are in bytes and are multiples of the
 * logical sector size.  There is no upper limit on the length: the system
 * splits it as the device needs.  The buffer is mapped in the kernel and
 * stays so until the request is done.
 *
 * done is called exactly once, perhaps in completion context, perhaps
 * before os_bdev_submit returns, with 0 or a positive errno.  The request
 * belongs to the caller again as soon as done is called.
 */
struct os_io {
	struct os_bdev	 *bdev;
	int		  op;
	unsigned int	  flags;
	uint64_t	  offset;
	uint64_t	  length;
	void		 *data;
	void		(*done)(struct os_io *, int error);
	void		 *arg;
	void		 *os_private[4];
};

void	 os_bdev_submit(struct os_io *io);
uint64_t os_bdev_size(struct os_bdev *b);		/* bytes */
unsigned int os_bdev_sector_size(struct os_bdev *b);	/* logical */
unsigned int os_bdev_phys_sector_size(struct os_bdev *b);
bool	 os_bdev_readonly(struct os_bdev *b);
bool	 os_bdev_has_write_cache(struct os_bdev *b);
bool	 os_bdev_can_discard(struct os_bdev *b);
const char *os_bdev_name(struct os_bdev *b);

#endif /* _PORT_OS_BLOCK_H_ */
