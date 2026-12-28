/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_CAPABILITY_H_
#define _PORT_LINUX_CAPABILITY_H_

#include "os_vfs.h"

#define CAP_FOWNER		OS_PRIV_OWNER
#define CAP_FSETID		OS_PRIV_SETID
#define CAP_SYS_ADMIN		OS_PRIV_ADMIN
#define CAP_SYS_RESOURCE	OS_PRIV_RESOURCE

#define capable(cap)		os_cred_has(cap)
#define capable_noaudit(cap)	os_cred_has(cap)

#endif /* _PORT_LINUX_CAPABILITY_H_ */
