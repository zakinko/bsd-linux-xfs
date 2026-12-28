/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_CONTAINER_OF_H_
#define _PORT_LINUX_CONTAINER_OF_H_

#include <linux/stddef.h>

/*
 * The comparison is there to have the compiler object when ptr does not
 * point at that member.
 */
#undef container_of
#define container_of(ptr, type, member) ({				\
	const volatile void *xport_co = (ptr);				\
	(void)sizeof((ptr) == &((type *)0)->member);			\
	(type *)((uintptr_t)xport_co - offsetof(type, member));		\
})

#endif /* _PORT_LINUX_CONTAINER_OF_H_ */
