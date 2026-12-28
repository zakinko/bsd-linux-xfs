/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_WRITEBACK_H_
#define _PORT_LINUX_WRITEBACK_H_

#include <linux/pagemap.h>

struct xport_wb;

/* What the system wants written: see xport_writeback. */
struct writeback_control {
	struct xport_wb	**wbs;
	unsigned int	  nwbs;
};

#endif /* _PORT_LINUX_WRITEBACK_H_ */
