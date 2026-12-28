/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_UACCESS_H_
#define _PORT_LINUX_UACCESS_H_

/*
 * The ioctl functions in the core take a pointer to the caller's structure.
 * The system copies an ioctl argument in and out itself, so by the time XFS
 * sees it, it is an address in the kernel.
 */

#ifndef __user
#define __user
#endif

#define copy_from_user(to, from, n)	(memcpy((to), (from), (n)), 0UL)
#define copy_to_user(to, from, n)	(memcpy((to), (from), (n)), 0UL)

#endif /* _PORT_LINUX_UACCESS_H_ */
