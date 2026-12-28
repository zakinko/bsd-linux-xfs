/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * A hash table that grows by one bucket at a time (linear hashing, Litwin
 * 1980).
 *
 * The number of buffers XFS caches ranges from a few to millions, so a table
 * of fixed size would be either too large or too slow.  Growing one bucket
 * for one insertion spreads the work evenly, and there is never a moment
 * when everything is rehashed with a lock held.  The table does not shrink:
 * what it keeps is a pointer for each buffer there was at the peak.
 *
 * The buckets are divided into XPORT_RHT_MIN stripes by the lowest bits of
 * the hash.  A new bucket takes its entries from the one whose number is the
 * same without the highest bit, which is in the same stripe.  So one lock
 * covers a split, and the stripe of an entry never changes.
 *
 * A reader takes no lock.  An entry it finds is right in any case.  If it
 * finds none, a split may have led it from one chain into another; the
 * sequence number of the stripe, odd during a split, tells, and then it
 * looks again with the lock.
 */

#include <linux/log2.h>
#include <linux/rhashtable.h>

struct xport_rht_stripe {
	os_spin_t	lock;
	unsigned int	seq;
} __aligned(64);

#define RHT_MAX		(XPORT_RHT_MIN << (XPORT_RHT_SEGS - 1))

/*
 * Mixing with a secret keeps someone who prepares a disk from choosing block
 * numbers that all fall into one bucket.
 */
static uint64_t
hash_key(const struct rhashtable *ht, const void *key)
{
	const unsigned char *p = key;
	uint64_t h = ht->seed, w;
	size_t left, n;

	for (left = ht->p.key_len; left > 0; left -= n, p += n) {
		n = left < sizeof(w) ? left : sizeof(w);
		w = 0;
		memcpy(&w, p, n);
		h = (h ^ w) * 0x9e3779b97f4a7c15ULL;
		h ^= h >> 32;
	}
	h *= 0xd6e8feb86659fd93ULL;
	return h ^ (h >> 32);
}

static void *
obj_of(const struct rhashtable *ht, struct rhash_head *head)
{
	return (char *)head - ht->p.head_offset;
}

static uint64_t
hash_obj(const struct rhashtable *ht, struct rhash_head *head)
{
	return hash_key(ht, (char *)obj_of(ht, head) + ht->p.key_offset);
}

static struct xport_rht_stripe *
stripe_of(const struct rhashtable *ht, uint64_t hash)
{
	return &ht->stripes[hash % XPORT_RHT_MIN];
}

/* Segment 0 has the first XPORT_RHT_MIN buckets, segment s 2^(s-1) times. */
static struct rhash_head **
bucket_at(const struct rhashtable *ht, unsigned int b)
{
	unsigned int top;

	if (b < XPORT_RHT_MIN)
		return &ht->seg[0][b];
	top = ilog2(b);
	return &ht->seg[top - XPORT_RHT_SHIFT + 1][b - (1U << top)];
}

/*
 * With n buckets and 2^k < n <= 2^(k+1), the last k + 1 bits of the hash say
 * which, or the last k if there is no such bucket yet.
 */
static struct rhash_head **
bucket_of(const struct rhashtable *ht, uint64_t hash)
{
	unsigned int n = __atomic_load_n(&ht->nbuckets, __ATOMIC_ACQUIRE);
	unsigned int half = 1U << ilog2(n - 1);
	unsigned int b = hash & (2 * half - 1);

	return bucket_at(ht, b < n ? b : b - half);
}

static struct rhash_head *
next_load(struct rhash_head *const *p)
{
	return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

/*
 * Every change to a chain is a release, for a reader that finds the entry,
 * and so that one that was led astray by a split sees the odd number.
 */
static void
next_store(struct rhash_head **p, struct rhash_head *head)
{
	__atomic_store_n(p, head, __ATOMIC_RELEASE);
}

static void *
chain_find(struct rhashtable *ht, const void *key, uint64_t hash)
{
	struct rhashtable_compare_arg arg = { .ht = ht, .key = key };
	struct rhash_head *e;

	for (e = next_load(bucket_of(ht, hash)); e != NULL;
	    e = next_load(&e->next))
		if (ht->p.obj_cmpfn(&arg, obj_of(ht, e)) == 0)
			return obj_of(ht, e);
	return NULL;
}

void *
xport_rhashtable_lookup(struct rhashtable *ht, const void *key)
{
	uint64_t hash = hash_key(ht, key);
	struct xport_rht_stripe *st = stripe_of(ht, hash);
	unsigned int seq;
	void *obj;

	seq = __atomic_load_n(&st->seq, __ATOMIC_ACQUIRE);
	obj = chain_find(ht, key, hash);
	if (obj != NULL || ((seq & 1) == 0 &&
	    __atomic_load_n(&st->seq, __ATOMIC_RELAXED) == seq))
		return obj;

	os_spin_enter(&st->lock);
	obj = chain_find(ht, key, hash);
	os_spin_exit(&st->lock);
	return obj;
}

/* Move what belongs into bucket new out of old. */
static void
split_chain(struct rhashtable *ht, struct rhash_head **old, unsigned int new)
{
	struct rhash_head **to = bucket_at(ht, new);
	unsigned int mask = 2 * (1U << ilog2(new)) - 1;
	struct rhash_head *e;

	while ((e = *old) != NULL) {
		if ((hash_obj(ht, e) & mask) != new) {
			old = &e->next;
			continue;
		}
		next_store(old, e->next);
		next_store(&e->next, *to);
		next_store(to, e);
	}
}

/* Make room for bucket n.  If there is no memory, the next one will try. */
static bool
get_segment(struct rhashtable *ht, unsigned int n)
{
	struct rhash_head ***seg = &ht->seg[ilog2(n) - XPORT_RHT_SHIFT + 1];

	if (*seg == NULL)
		*seg = os_alloc((size_t)(1U << ilog2(n)) * sizeof(**seg),
		    OS_M_NOSLEEP | OS_M_ZERO);
	return *seg != NULL;
}

static void
add_bucket(struct rhashtable *ht)
{
	unsigned int n = ht->nbuckets;
	struct xport_rht_stripe *st = stripe_of(ht, n);

	if (n >= RHT_MAX || !get_segment(ht, n))
		return;
	os_spin_enter(&st->lock);
	__atomic_store_n(&st->seq, st->seq + 1, __ATOMIC_RELAXED);
	split_chain(ht, bucket_at(ht, n - (1U << ilog2(n))), n);
	__atomic_store_n(&ht->nbuckets, n + 1, __ATOMIC_RELEASE);
	__atomic_store_n(&st->seq, st->seq + 1, __ATOMIC_RELEASE);
	os_spin_exit(&st->lock);
}

/*
 * One bucket for each entry.  If someone else is at it this one is left out,
 * so there are up to two to catch up.
 */
static void
maybe_grow(struct rhashtable *ht)
{
	int i;

	if (__atomic_load_n(&ht->nelems, __ATOMIC_RELAXED) <=
	    __atomic_load_n(&ht->nbuckets, __ATOMIC_RELAXED))
		return;
	if (__atomic_exchange_n(&ht->growing, true, __ATOMIC_ACQUIRE))
		return;
	for (i = 0; i < 2; i++)
		if (__atomic_load_n(&ht->nelems, __ATOMIC_RELAXED) >
		    ht->nbuckets)
			add_bucket(ht);
	__atomic_store_n(&ht->growing, false, __ATOMIC_RELEASE);
}

void *
xport_rhashtable_get_insert(struct rhashtable *ht, struct rhash_head *head)
{
	const void *key = (char *)obj_of(ht, head) + ht->p.key_offset;
	uint64_t hash = hash_key(ht, key);
	struct xport_rht_stripe *st = stripe_of(ht, hash);
	struct rhash_head **bucket;
	void *obj;

	os_spin_enter(&st->lock);
	obj = chain_find(ht, key, hash);
	if (obj == NULL) {
		bucket = bucket_of(ht, hash);
		next_store(&head->next, *bucket);
		next_store(bucket, head);
		__atomic_fetch_add(&ht->nelems, 1, __ATOMIC_RELAXED);
	}
	os_spin_exit(&st->lock);
	if (obj == NULL)
		maybe_grow(ht);
	return obj;
}

/* head->next stays, for readers that are at head. */
int
xport_rhashtable_remove(struct rhashtable *ht, struct rhash_head *head)
{
	uint64_t hash = hash_obj(ht, head);
	struct xport_rht_stripe *st = stripe_of(ht, hash);
	struct rhash_head **p;
	int error = -ENOENT;

	os_spin_enter(&st->lock);
	for (p = bucket_of(ht, hash); *p != NULL && *p != head; )
		p = &(*p)->next;
	if (*p != NULL) {
		next_store(p, head->next);
		__atomic_fetch_sub(&ht->nelems, 1, __ATOMIC_RELAXED);
		error = 0;
	}
	os_spin_exit(&st->lock);
	return error;
}

int
xport_rhashtable_init(struct rhashtable *ht, const struct rhashtable_params *p)
{
	unsigned int i;

	if (p->obj_cmpfn == NULL || p->key_len == 0)
		return -EINVAL;
	*ht = (struct rhashtable) { .p = *p, .nbuckets = XPORT_RHT_MIN };
	ht->stripes = os_alloc(XPORT_RHT_MIN * sizeof(*ht->stripes),
	    OS_M_ZERO);
	ht->seg[0] = os_alloc(XPORT_RHT_MIN * sizeof(**ht->seg), OS_M_ZERO);
	if (ht->stripes == NULL || ht->seg[0] == NULL) {
		if (ht->stripes != NULL)
			os_free(ht->stripes,
			    XPORT_RHT_MIN * sizeof(*ht->stripes));
		if (ht->seg[0] != NULL)
			os_free(ht->seg[0], XPORT_RHT_MIN * sizeof(**ht->seg));
		return -ENOMEM;
	}
	for (i = 0; i < XPORT_RHT_MIN; i++)
		os_spin_init(&ht->stripes[i].lock, "xfsrht");
	os_random(&ht->seed, sizeof(ht->seed));
	return 0;
}

void
xport_rhashtable_destroy(struct rhashtable *ht)
{
	unsigned int i, n;

	for (i = 0; i < XPORT_RHT_MIN; i++)
		os_spin_destroy(&ht->stripes[i].lock);
	os_free(ht->stripes, XPORT_RHT_MIN * sizeof(*ht->stripes));
	ht->stripes = NULL;
	for (i = 0, n = XPORT_RHT_MIN; i < XPORT_RHT_SEGS; i++) {
		if (ht->seg[i] != NULL)
			os_free(ht->seg[i], n * sizeof(**ht->seg));
		ht->seg[i] = NULL;
		if (i > 0)
			n *= 2;
	}
}
