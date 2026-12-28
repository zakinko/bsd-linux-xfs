/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SECURITY_H_
#define _PORT_LINUX_SECURITY_H_

#include <linux/fs.h>

/* No security module, so no attribute to give to a new file. */
#define security_inode_init_security(ip, dir, name, fn, arg)		\
	((void)(dir), (void)(name), (void)(fn), 0)

#endif /* _PORT_LINUX_SECURITY_H_ */
