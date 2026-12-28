/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SWAP_H_
#define _PORT_LINUX_SWAP_H_

/*
 * Swapping to a file.  A system that wants to can find the blocks with
 * xport_read_map.
 */
struct block_device;

struct swap_info_struct {
	struct block_device	*bdev;
};

#endif /* _PORT_LINUX_SWAP_H_ */
