/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/bug.h>
#include <linux/printk.h>

void
xport_bug(const char *file, int line, const char *func)
{
	os_panic("XFS: bug at %s:%d in %s", file, line, func);
}

void
xport_warn(const char *file, int line, const char *func)
{
	printk(KERN_WARNING "XFS: warning at %s:%d in %s\n", file, line, func);
	os_backtrace();
}
