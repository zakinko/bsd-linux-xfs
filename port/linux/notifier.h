/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_NOTIFIER_H_
#define _PORT_LINUX_NOTIFIER_H_

/*
 * Only the types.  The chains themselves are for the online check, which is
 * not ported.
 */
struct notifier_block;

typedef int (*notifier_fn_t)(struct notifier_block *, unsigned long, void *);

struct notifier_block {
	notifier_fn_t		 notifier_call;
	struct notifier_block	*next;
	int			 priority;
};

#define NOTIFY_DONE	0

#endif /* _PORT_LINUX_NOTIFIER_H_ */
