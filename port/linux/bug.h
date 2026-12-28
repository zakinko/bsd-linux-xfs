/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_BUG_H_
#define _PORT_LINUX_BUG_H_

#include <linux/build_bug.h>
#include <linux/types.h>

void	xport_bug(const char *file, int line, const char *func)
	    __attribute__((__noreturn__, __cold__));
void	xport_warn(const char *file, int line, const char *func)
	    __attribute__((__cold__));

#undef BUG
#define BUG()		xport_bug(__FILE__, __LINE__, __func__)
#undef BUG_ON
#define BUG_ON(c)							\
	do {								\
		if (unlikely(c))					\
			BUG();						\
	} while (0)

/*
 * Report, and go on.  The value is whether c was true.
 */
#undef WARN_ON
#define WARN_ON(c) ({							\
	bool xport_w = !!(c);						\
	if (unlikely(xport_w))						\
		xport_warn(__FILE__, __LINE__, __func__);		\
	unlikely(xport_w);						\
})

#undef WARN_ON_ONCE
#define WARN_ON_ONCE(c) ({						\
	static bool xport_done;						\
	bool xport_w = !!(c);						\
	if (unlikely(xport_w) &&					\
	    !__atomic_exchange_n(&xport_done, true, __ATOMIC_RELAXED))	\
		xport_warn(__FILE__, __LINE__, __func__);		\
	unlikely(xport_w);						\
})

#endif /* _PORT_LINUX_BUG_H_ */
