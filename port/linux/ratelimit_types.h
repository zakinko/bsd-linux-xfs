/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RATELIMIT_TYPES_H_
#define _PORT_LINUX_RATELIMIT_TYPES_H_

#include <asm/param.h>
#include <linux/types.h>

#undef DEFAULT_RATELIMIT_INTERVAL
#define DEFAULT_RATELIMIT_INTERVAL	(5 * HZ)
#undef DEFAULT_RATELIMIT_BURST
#define DEFAULT_RATELIMIT_BURST		10

/*
 * At most burst in interval jiffies.  There is no lock to be set up or torn
 * down; see port/ratelimit.c.
 */
struct ratelimit_state {
	int		interval;
	int		burst;
	int		passed;
	int		missed;
	unsigned int	begin;		/* milliseconds */
	bool		started;
	bool		busy;
};

#undef DEFINE_RATELIMIT_STATE
#define DEFINE_RATELIMIT_STATE(name, i, b)				\
	struct ratelimit_state name = { .interval = (i), .burst = (b) }

/* True if the caller may go ahead.  Any context. */
#undef __ratelimit
#define __ratelimit(rs)		xport_ratelimit(rs, __func__)
#undef ___ratelimit
#define ___ratelimit(rs, who)	xport_ratelimit(rs, who)
int	xport_ratelimit(struct ratelimit_state *rs, const char *who);

#endif /* _PORT_LINUX_RATELIMIT_TYPES_H_ */
