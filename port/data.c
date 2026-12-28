/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/radix-tree.h>
#include "data.h"
#include "printk.h"

void
xport_data_init(void)
{
	xport_printk_init();
}

void
xport_data_fini(void)
{
	xport_radix_fini();
}
