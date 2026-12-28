/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_GFP_H_
#define _PORT_LINUX_GFP_H_

#include "os.h"
#include <linux/types.h>

/*
 * How to look for memory.  Only sleeping, NOFS, zeroing and not failing make
 * a difference here; the rest is advice for Linux's allocator.
 */
typedef unsigned int gfp_t;

#define __GFP_RECLAIMABLE	0x00010U
#define __GFP_IO		0x00040U
#define __GFP_FS		0x00080U
#define __GFP_ZERO		0x00100U
#define __GFP_DIRECT_RECLAIM	0x00400U	/* may sleep */
#define __GFP_KSWAPD_RECLAIM	0x00800U
#define __GFP_NOWARN		0x02000U
#define __GFP_RETRY_MAYFAIL	0x04000U
#define __GFP_NOFAIL		0x08000U
#define __GFP_NORETRY		0x10000U
#define __GFP_NOLOCKDEP		0x20000U

#define __GFP_RECLAIM	(__GFP_DIRECT_RECLAIM | __GFP_KSWAPD_RECLAIM)
#define GFP_ATOMIC	__GFP_KSWAPD_RECLAIM
#define GFP_NOIO	__GFP_RECLAIM
#define GFP_NOFS	(__GFP_RECLAIM | __GFP_IO)
#define GFP_KERNEL	(__GFP_RECLAIM | __GFP_IO | __GFP_FS)

/* The OS_M_* flags that say the same, in the calling thread. */
int	 xport_gfp_to_os(gfp_t);

#endif /* _PORT_LINUX_GFP_H_ */
