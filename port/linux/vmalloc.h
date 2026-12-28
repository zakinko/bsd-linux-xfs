/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_VMALLOC_H_
#define _PORT_LINUX_VMALLOC_H_

#include <linux/slab.h>

/*
 * The same memory as kmalloc's, but aligned to a page, and
 * is_vmalloc_addr can tell it: XFS picks the function that frees a buffer by
 * that.  It only knows the address of the first byte.
 */
#define __vmalloc		xport_vmalloc
#define vmalloc(n)		__vmalloc(n, GFP_KERNEL)
#define vfree(p)		kfree(p)
#define is_vmalloc_addr		xport_is_vmalloc_addr

void	*__vmalloc(size_t, gfp_t);
bool	 is_vmalloc_addr(const void *);

#endif /* _PORT_LINUX_VMALLOC_H_ */
