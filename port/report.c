/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "os.h"
#include "report.h"
#include <linux/printk.h>

void
xport_report(const char *fmt, ...)
{
	struct va_format vaf;
	va_list ap;

	va_start(ap, fmt);
	vaf.fmt = fmt;
	vaf.va = &ap;
	(void)printk(KERN_ERR "%pV\n", &vaf);
	va_end(ap);
	os_backtrace();
}
