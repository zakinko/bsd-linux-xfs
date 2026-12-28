/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RATELIMIT_H_
#define _PORT_LINUX_RATELIMIT_H_

#include <linux/ratelimit_types.h>

static inline void
ratelimit_state_init(struct ratelimit_state *rs, int interval, int burst)
{
	*rs = (struct ratelimit_state) {
		.interval = interval,
		.burst = burst,
	};
}

#endif /* _PORT_LINUX_RATELIMIT_H_ */
