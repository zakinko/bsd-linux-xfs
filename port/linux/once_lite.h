/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_ONCE_LITE_H_
#define _PORT_LINUX_ONCE_LITE_H_

#include <linux/compiler.h>

/* Call func the first time we get here.  The value is whether it was. */
#define DO_ONCE_LITE(func, ...)	__extension__ ({			\
	static bool __once_done;					\
	bool __once_first = !READ_ONCE(__once_done);			\
									\
	if (unlikely(__once_first)) {					\
		WRITE_ONCE(__once_done, true);				\
		func(__VA_ARGS__);					\
	}								\
	unlikely(__once_first);						\
})

#endif /* _PORT_LINUX_ONCE_LITE_H_ */
