/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "os.h"
#include "report.h"

#define REPORT_LEVEL	3	/* an error */

void
xport_report(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	os_vlog(REPORT_LEVEL, fmt, ap);
	va_end(ap);
	os_backtrace();
}
