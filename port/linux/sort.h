/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SORT_H_
#define _PORT_LINUX_SORT_H_

#include <linux/types.h>

typedef int (*cmp_func_t)(const void *a, const void *b);
typedef void (*swap_func_t)(void *a, void *b, int size);

/*
 * Sort in place, without recursion or memory.  Entries that compare equal
 * may change places.  swap_fn is NULL to have the bytes swapped.
 */
#define sort	xport_sort
void	xport_sort(void *base, size_t num, size_t size, cmp_func_t cmp,
	    swap_func_t swap_fn);

#endif /* _PORT_LINUX_SORT_H_ */
