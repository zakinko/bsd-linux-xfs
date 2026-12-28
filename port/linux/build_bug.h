/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_BUILD_BUG_H_
#define _PORT_LINUX_BUILD_BUG_H_

#include "os.h"

/*
 * With and without a message.
 */
#undef static_assert
#define static_assert(e, ...)	xport_static_assert(e, ##__VA_ARGS__, #e)
#define xport_static_assert(e, msg, ...)	_Static_assert(e, msg)

#undef BUILD_BUG_ON
#define BUILD_BUG_ON(e)							\
	do {								\
		_Static_assert(!(e), "BUILD_BUG_ON: " #e);		\
	} while (0)

#endif /* _PORT_LINUX_BUILD_BUG_H_ */
