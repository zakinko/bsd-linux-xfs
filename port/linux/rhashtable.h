/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RHASHTABLE_H_
#define _PORT_LINUX_RHASHTABLE_H_

#include <linux/err.h>
#include <linux/types.h>

/*
 * A hash table that is looked up without a lock, under rcu_read_lock, and
 * changed by several at once.  An object that was taken out may be freed
 * only once the readers have left.
 */
struct rhash_head {
	struct rhash_head *next;
};

struct rhashtable;

struct rhashtable_compare_arg {
	struct rhashtable	*ht;
	const void		*key;
};

/*
 * obj_cmpfn returns zero if the object has the key.  The key is hashed as
 * key_len bytes, but may point to more that only obj_cmpfn looks at.  The
 * sizes and automatic_shrinking are hints, not used here.
 */
struct rhashtable_params {
	u16	nelem_hint;
	u16	key_len;
	u16	key_offset;
	u16	head_offset;
	unsigned int max_size;
	u16	min_size;
	bool	automatic_shrinking;
	int	(*obj_cmpfn)(struct rhashtable_compare_arg *arg,
		    const void *obj);
};

/* The first segment has XPORT_RHT_MIN buckets, the others double. */
#define XPORT_RHT_SHIFT		6
#define XPORT_RHT_MIN		(1U << XPORT_RHT_SHIFT)
#define XPORT_RHT_SEGS		16

struct xport_rht_stripe;

struct rhashtable {
	struct rhashtable_params p;
	uint64_t		 seed;
	struct xport_rht_stripe	*stripes;	/* XPORT_RHT_MIN of them */
	struct rhash_head	**seg[XPORT_RHT_SEGS];
	unsigned int		 nbuckets;
	unsigned int		 nelems;
	bool			 growing;
};

/*
 * init and destroy may sleep; the others may be called in completion
 * context.  destroy does not look at what is still in the table.
 */
#define rhashtable_init		xport_rhashtable_init
#define rhashtable_destroy	xport_rhashtable_destroy
int	xport_rhashtable_init(struct rhashtable *ht,
	    const struct rhashtable_params *p);
void	xport_rhashtable_destroy(struct rhashtable *ht);

/*
 * The table keeps the parameters it was made with, so the ones passed in,
 * which must be the same, are not looked at.
 */
#define rhashtable_lookup(ht, key, params)				\
	((void)(params), xport_rhashtable_lookup(ht, key))
#define rhashtable_lookup_get_insert_fast(ht, head, params)		\
	((void)(params), xport_rhashtable_get_insert(ht, head))
#define rhashtable_remove_fast(ht, head, params)			\
	((void)(params), xport_rhashtable_remove(ht, head))

void	*xport_rhashtable_lookup(struct rhashtable *ht, const void *key);
/* The object that already has the key, or NULL if head was put in. */
void	*xport_rhashtable_get_insert(struct rhashtable *ht,
	    struct rhash_head *head);
/* 0, or -ENOENT. */
int	xport_rhashtable_remove(struct rhashtable *ht,
	    struct rhash_head *head);

#endif /* _PORT_LINUX_RHASHTABLE_H_ */
