/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_KDEV_T_H_
#define _PORT_LINUX_KDEV_T_H_

#include <linux/types.h>

/*
 * dev_t under xfs/ is Linux's, not the system's; the glue converts when it
 * fills in or reads i_rdev.
 */
#define MINORBITS	20
#define MINORMASK	((1U << MINORBITS) - 1)

#define MAJOR(dev)	((unsigned int)((dev) >> MINORBITS))
#define MINOR(dev)	((unsigned int)((dev) & MINORMASK))
#define MKDEV(ma, mi)	((dev_t)(((ma) << MINORBITS) | (mi)))

/*
 * What Linux hands to user programs: 12 bits of major and 20 of minor, with
 * the low 8 of the minor at the bottom and the rest above the major.
 */
static inline u32
new_encode_dev(dev_t dev)
{
	unsigned int minor = MINOR(dev);

	return (minor & 0xff) | (MAJOR(dev) << 8) | ((minor & ~0xffU) << 12);
}

static inline dev_t
new_decode_dev(u32 dev)
{
	return MKDEV((dev >> 8) & 0xfff, (dev & 0xff) | ((dev >> 12) & 0xfff00));
}

static inline u64
huge_encode_dev(dev_t dev)
{
	return new_encode_dev(dev);
}

/*
 * What is on the disk, from System V: 14 bits of major and 18 of minor.
 */
static inline bool
sysv_valid_dev(dev_t dev)
{
	return MAJOR(dev) < (1U << 14) && MINOR(dev) < (1U << 18);
}

static inline u32
sysv_encode_dev(dev_t dev)
{
	return MINOR(dev) | (MAJOR(dev) << 18);
}

static inline unsigned int
sysv_major(u32 dev)
{
	return (dev >> 18) & 0x3fff;
}

static inline unsigned int
sysv_minor(u32 dev)
{
	return dev & 0x3ffff;
}

#endif /* _PORT_LINUX_KDEV_T_H_ */
