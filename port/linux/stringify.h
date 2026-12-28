/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_STRINGIFY_H_
#define _PORT_LINUX_STRINGIFY_H_

#undef __stringify
#define __stringify(x...)	xport_stringify(x)
#define xport_stringify(x...)	#x

#endif /* _PORT_LINUX_STRINGIFY_H_ */
