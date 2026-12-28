/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "os.h"
#include <linux/rcupdate.h>
#include <linux/slab.h>

static void
call_back(struct os_rcu *r)
{
	struct callback_head *h = (struct callback_head *)(void *)
	    ((char *)r - offsetof(struct callback_head, os));

	h->func(h);
}

void
xport_call_rcu(struct callback_head *h, void (*func)(struct callback_head *))
{

	h->func = func;
	os_rcu_call(&h->os, call_back);
}

void
xport_kfree_rcu(const void *p)
{

	if (p == NULL)
		return;
	os_rcu_synchronize();
	kfree(p);
}
