/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LIST_SORT_H_
#define _PORT_LINUX_LIST_SORT_H_

#include <linux/types.h>

/*
 * cmp returns more than zero if a belongs behind b, and anything else if
 * not.  Entries that compare equal stay in the order they were in.
 */
typedef int (*list_cmp_func_t)(void *priv, const struct list_head *a,
	    const struct list_head *b);

#define list_sort	xport_list_sort
void	xport_list_sort(void *priv, struct list_head *head,
	    list_cmp_func_t cmp);

#endif /* _PORT_LINUX_LIST_SORT_H_ */
