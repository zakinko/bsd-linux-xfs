/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/math64.h>
#include <linux/printk.h>
#include <linux/ratelimit.h>

/*
 * Whoever finds the state busy is told no.  That is right for messages,
 * needs no lock of the system's in what may be a static initializer, and
 * cannot hang if an interrupt comes in the middle.
 */
int
xport_ratelimit(struct ratelimit_state *rs, const char *who)
{
	unsigned int now;
	int missed = 0;
	bool ok;

	if (rs->interval <= 0)
		return 1;
	if (__atomic_exchange_n(&rs->busy, true, __ATOMIC_ACQUIRE))
		return 0;

	now = (unsigned int)div_u64(os_uptime(), 1000000);
	if (!rs->started ||
	    now - rs->begin >= (unsigned int)rs->interval * (1000 / HZ)) {
		missed = rs->missed;
		rs->missed = 0;
		rs->passed = 0;
		rs->begin = now;
		rs->started = true;
	}
	ok = rs->passed < rs->burst;
	if (ok)
		rs->passed++;
	else if (rs->missed < __INT_MAX__)
		rs->missed++;
	__atomic_store_n(&rs->busy, false, __ATOMIC_RELEASE);

	if (missed > 0)
		printk(KERN_WARNING "%s: %d messages left out\n", who, missed);
	return ok;
}
