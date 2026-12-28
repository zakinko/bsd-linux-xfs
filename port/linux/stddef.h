/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_STDDEF_H_
#define _PORT_LINUX_STDDEF_H_

#include "os.h"

#ifndef offsetof
#define offsetof(type, member)	__builtin_offsetof(type, member)
#endif

#undef sizeof_field
#define sizeof_field(type, member)	sizeof(((type *)0)->member)

#undef offsetofend
#define offsetofend(type, member)					\
	(offsetof(type, member) + sizeof_field(type, member))

#endif /* _PORT_LINUX_STDDEF_H_ */
