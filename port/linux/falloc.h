/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FALLOC_H_
#define _PORT_LINUX_FALLOC_H_

#include <linux/types.h>

/*
 * What to do with the space of a file.  The numbers are those of Linux, for a
 * system that passes them on.
 */
#define FALLOC_FL_ALLOCATE_RANGE	0x00
#define FALLOC_FL_KEEP_SIZE		0x01
#define FALLOC_FL_PUNCH_HOLE		0x02
#define FALLOC_FL_COLLAPSE_RANGE	0x08
#define FALLOC_FL_ZERO_RANGE		0x10
#define FALLOC_FL_INSERT_RANGE		0x20
#define FALLOC_FL_UNSHARE_RANGE		0x40
#define FALLOC_FL_WRITE_ZEROES		0x80

/* All but KEEP_SIZE; at most one of them. */
#define FALLOC_FL_MODE_MASK	(FALLOC_FL_PUNCH_HOLE |			\
	FALLOC_FL_COLLAPSE_RANGE | FALLOC_FL_ZERO_RANGE |		\
	FALLOC_FL_INSERT_RANGE | FALLOC_FL_UNSHARE_RANGE |		\
	FALLOC_FL_WRITE_ZEROES)

#endif /* _PORT_LINUX_FALLOC_H_ */
