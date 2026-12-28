/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SHRINKER_H_
#define _PORT_LINUX_SHRINKER_H_

#include <linux/types.h>
#include <linux/compiler.h>
#include <linux/gfp.h>

/*
 * How XFS gives memory back.  count_objects says how many objects could go,
 * scan_objects looks at nr_to_scan of them and says how many it freed.
 */
struct shrink_control {
	gfp_t		gfp_mask;
	int		nid;
	unsigned long	nr_to_scan;
	unsigned long	nr_scanned;
};

struct shrinker {
	unsigned long	(*count_objects)(struct shrinker *,
			    struct shrink_control *);
	unsigned long	(*scan_objects)(struct shrinker *,
			    struct shrink_control *);
	long		 batch;			/* 0 leaves it to us */
	int		 seeks;
	void		*private_data;

	/* The rest is for port/. */
	char		*name;
	unsigned long	 left;
	struct os_reclaim *os;
};

#define SHRINK_STOP		(~0UL)	/* scan: no use trying further */
#define DEF_PRIORITY		12
#define SHRINKER_NUMA_AWARE	0x01	/* flags: advice */
#define SHRINKER_NONSLAB	0x02

#define shrinker_alloc		xport_shrinker_alloc
#define shrinker_register	xport_shrinker_register
#define shrinker_free		xport_shrinker_free

struct shrinker *shrinker_alloc(unsigned int, const char *, ...) __printf(2, 3);
void	 shrinker_register(struct shrinker *);
void	 shrinker_free(struct shrinker *);	/* registered or not */

#endif /* _PORT_LINUX_SHRINKER_H_ */
