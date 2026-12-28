/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_MODULE_H_
#define _PORT_LINUX_MODULE_H_

/*
 * XFS is started and stopped by xport_init() and xport_fini(), which call the
 * two functions named here.
 */

#include <linux/init.h>
#include <linux/kobject.h>

struct module;

#define THIS_MODULE		((struct module *)0)

#define module_init(fn)							\
	int xport_module_init(void) { return fn(); }			\
	struct xport_module_dummy
#define module_exit(fn)							\
	void xport_module_exit(void) { fn(); }				\
	struct xport_module_dummy

#define MODULE_AUTHOR(s)	struct xport_module_dummy
#define MODULE_DESCRIPTION(s)	struct xport_module_dummy
#define MODULE_LICENSE(s)	struct xport_module_dummy
#define MODULE_ALIAS_FS(s)	struct xport_module_dummy
#define MODULE_SOFTDEP(s)	struct xport_module_dummy

int	 xport_module_init(void);
void	 xport_module_exit(void);

#endif /* _PORT_LINUX_MODULE_H_ */
