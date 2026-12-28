/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FIEMAP_H_
#define _PORT_LINUX_FIEMAP_H_

#include <linux/types.h>

#define FIEMAP_FLAG_XATTR	0x2

struct fiemap_extent_info {
	unsigned int	 fi_flags;
};

#endif /* _PORT_LINUX_FIEMAP_H_ */
