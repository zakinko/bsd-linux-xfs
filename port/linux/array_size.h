/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_ARRAY_SIZE_H_
#define _PORT_LINUX_ARRAY_SIZE_H_

/*
 * The added zero fails to compile when a is a pointer.
 */
#undef ARRAY_SIZE
#define ARRAY_SIZE(a)							\
	(sizeof(a) / sizeof((a)[0]) + xport_not_array(a))
#define xport_not_array(a)						\
	(0 * sizeof(struct { int : -!!__builtin_types_compatible_p(	\
	    __typeof__(a), __typeof__(&(a)[0])); int xport_pad; }))

#endif /* _PORT_LINUX_ARRAY_SIZE_H_ */
