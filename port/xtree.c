/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The tree behind radix_tree_root and xarray.
 *
 * Each node has 64 slots.  Those of a leaf, a node with shift 0, hold the
 * entries; those of a node with shift s hold the nodes for shift s - 6.  A
 * node can tell from its shift alone what it covers, so a reader that got
 * hold of the root needs nothing else, even while the tree grows or shrinks.
 *
 * What makes lookups without the lock safe: a node is complete before a
 * release store makes it reachable, an entry likewise, and a node that was
 * taken out keeps its contents until all readers have left.
 */

#include <linux/bitops.h>
#include <linux/container_of.h>
#include <linux/errno.h>
#include <linux/limits.h>
#include <linux/slab.h>
#include "xtree.h"

#define NODE_SHIFT	6
#define NODE_SLOTS	(1U << NODE_SHIFT)
#define NODE_LEVELS	((BITS_PER_LONG + NODE_SHIFT - 1) / NODE_SHIFT)
#define MARK_WORDS	(NODE_SLOTS / BITS_PER_LONG)

struct xtree_node {
	struct os_rcu		 rcu;
	unsigned int		 shift;		/* never changes */
	unsigned int		 count;		/* slots in use */
	void			*slots[NODE_SLOTS];
	unsigned long		 marks[XTREE_MARKS][MARK_WORDS];
};

/* The nodes from the root to a leaf. */
struct path {
	struct xtree_node	*node[NODE_LEVELS];
	unsigned int		 depth;
};

struct xtree_node *
xport_xtree_node_alloc(gfp_t gfp)
{
	return kzalloc(sizeof(struct xtree_node), gfp);
}

static void
node_free_rcu(struct os_rcu *r)
{
	kfree(container_of(r, struct xtree_node, rcu));
}

static void
node_free(struct xtree_node *n)
{
	os_rcu_call(&n->rcu, node_free_rcu);
}

/* A spare node is linked by its first slot, and otherwise zero. */
void
xport_xtree_spare_put(struct xtree_spare *s, struct xtree_node *n)
{
	n->slots[0] = s->first;
	s->first = n;
	s->count++;
}

struct xtree_node *
xport_xtree_spare_get(struct xtree_spare *s)
{
	struct xtree_node *n = s->first;

	if (n == NULL)
		return NULL;
	s->first = n->slots[0];
	s->count--;
	n->slots[0] = NULL;
	return n;
}

void
xport_xtree_spare_free(struct xtree_spare *s)
{
	struct xtree_node *n;

	while ((n = xport_xtree_spare_get(s)) != NULL)
		kfree(n);
}

/* The largest index that fits below a node with this shift. */
static unsigned long
shift_max(unsigned int shift)
{
	shift += NODE_SHIFT;
	return shift >= BITS_PER_LONG ? ULONG_MAX : (1UL << shift) - 1;
}

static unsigned int
slot_of(const struct xtree_node *n, unsigned long index)
{
	return (index >> n->shift) % NODE_SLOTS;
}

static void *
slot_load(const struct xtree_node *n, unsigned int slot)
{
	return __atomic_load_n(&n->slots[slot], __ATOMIC_ACQUIRE);
}

static void
slot_store(struct xtree_node *n, unsigned int slot, void *p)
{
	__atomic_store_n(&n->slots[slot], p, __ATOMIC_RELEASE);
}

static struct xtree_node *
root_load(const struct xtree *t)
{
	return __atomic_load_n(&t->root, __ATOMIC_ACQUIRE);
}

static void
root_store(struct xtree *t, struct xtree_node *n)
{
	__atomic_store_n(&t->root, n, __ATOMIC_RELEASE);
}

/*
 * Marks are changed by one at a time, so a load and a store will do.
 */
static void
mark_write(struct xtree_node *n, unsigned int mark, unsigned int slot, bool on)
{
	unsigned long *word = &n->marks[mark][xport_bit_word(slot)];
	unsigned long bit = xport_bit_mask(slot);

	__atomic_store_n(word, on ? *word | bit : *word & ~bit,
	    __ATOMIC_RELEASE);
}

static bool
mark_any(const struct xtree_node *n, unsigned int mark)
{
	return find_next_bit(n->marks[mark], NODE_SLOTS, 0) < NODE_SLOTS;
}

static void
root_mark_write(struct xtree *t, unsigned int mark, bool on)
{
	unsigned int bit = 1U << mark;

	__atomic_store_n(&t->marks, on ? t->marks | bit : t->marks & ~bit,
	    __ATOMIC_RELAXED);
}

/*
 * Lookup.
 */
void *
xport_xtree_load(const struct xtree *t, unsigned long index)
{
	const struct xtree_node *n = root_load(t);
	void *p;

	if (n == NULL || index > shift_max(n->shift))
		return NULL;
	for (;;) {
		p = slot_load(n, slot_of(n, index));
		if (p == NULL || n->shift == 0)
			return p;
		n = p;
	}
}

/* The first slot from start on that is in use, or has the mark. */
static unsigned int
node_scan(const struct xtree_node *n, unsigned int start, unsigned int mark)
{
	if (mark != XTREE_ANY)
		return find_next_bit(n->marks[mark], NODE_SLOTS, start);
	while (start < NODE_SLOTS &&
	    __atomic_load_n(&n->slots[start], __ATOMIC_RELAXED) == NULL)
		start++;
	return start;
}

/*
 * Step *index to the next multiple of 2^bits, or return false if there is
 * none up to max.
 */
static bool
index_skip(unsigned long *index, unsigned int bits,
    unsigned long max)
{
	unsigned long last = *index | (bits >= BITS_PER_LONG ?
	    ULONG_MAX : (1UL << bits) - 1);

	if (last >= max)
		return false;
	*index = last + 1;
	return true;
}

/*
 * The leaf in which to go on looking from *index.  *index moves up to where
 * that leaf begins, if it was before it.  Every turn moves *index up, unless
 * it goes down a level.
 */
static const struct xtree_node *
find_leaf(const struct xtree *t, unsigned long *index, unsigned long max,
    unsigned int mark)
{
	const struct xtree_node *n;
	unsigned int slot, found;

restart:
	n = root_load(t);
	if (n == NULL || *index > shift_max(n->shift))
		return NULL;
	while (n->shift != 0) {
		slot = slot_of(n, *index);
		found = node_scan(n, slot, mark);
		if (found == NODE_SLOTS) {
			if (!index_skip(index, n->shift + NODE_SHIFT, max))
				return NULL;
			goto restart;
		}
		if (found != slot) {
			*index &= ~shift_max(n->shift);
			*index |= (unsigned long)found << n->shift;
			if (*index > max)
				return NULL;
		}
		n = slot_load(n, found);
		if (n == NULL) {
			/* It went away since node_scan saw it. */
			goto restart;
		}
	}
	return n;
}

/*
 * The next entry from *index to max, and in *index where it is.  *leaf is
 * the leaf that *index lies in, or NULL to have it looked up.
 */
static void *
find_next(const struct xtree *t, const struct xtree_node **leaf,
    unsigned long *index, unsigned long max, unsigned int mark)
{
	unsigned int slot;
	void *p;

	if (*index > max)
		return NULL;
	for (;;) {
		if (*leaf == NULL)
			*leaf = find_leaf(t, index, max, mark);
		if (*leaf == NULL)
			return NULL;
		slot = node_scan(*leaf, *index % NODE_SLOTS, mark);
		if (slot < NODE_SLOTS) {
			*index = (*index & ~(unsigned long)(NODE_SLOTS - 1)) |
			    slot;
			if (*index > max)
				return NULL;
			p = slot_load(*leaf, slot);
			if (p != NULL)
				return p;
			/* Deleted just now: look behind it. */
		}
		if (!index_skip(index, slot < NODE_SLOTS ? 0 : NODE_SHIFT,
		    max))
			return NULL;
		if (*index % NODE_SLOTS == 0)
			*leaf = NULL;
	}
}

/* *index is changed only if something is found. */
void *
xport_xtree_find(const struct xtree *t, unsigned long *index,
    unsigned long max, unsigned int mark)
{
	const struct xtree_node *leaf = NULL;
	unsigned long i = *index;
	void *p;

	p = find_next(t, &leaf, &i, max, mark);
	if (p != NULL)
		*index = i;
	return p;
}

unsigned int
xport_xtree_gang(const struct xtree *t, void **results, unsigned long index,
    unsigned int nresults, unsigned int mark)
{
	const struct xtree_node *leaf = NULL;
	unsigned int n = 0;

	while (n < nresults) {
		results[n] = find_next(t, &leaf, &index, ULONG_MAX, mark);
		if (results[n] == NULL)
			break;
		n++;
		if (!index_skip(&index, 0, ULONG_MAX))
			break;
		if (index % NODE_SLOTS == 0)
			leaf = NULL;
	}
	return n;
}

/*
 * Insertion.
 */

/* The shift a root needs to have for index. */
static unsigned int
shift_for(unsigned int shift, unsigned long index)
{
	while (index > shift_max(shift))
		shift += NODE_SHIFT;
	return shift;
}

/* How many new nodes it takes to insert at index. */
unsigned int
xport_xtree_need(const struct xtree *t, unsigned long index)
{
	const struct xtree_node *n = t->root, *child;
	unsigned int shift;

	if (n == NULL)
		return shift_for(0, index) / NODE_SHIFT + 1;
	shift = shift_for(n->shift, index);
	if (shift > n->shift)
		return (shift - n->shift) / NODE_SHIFT + shift / NODE_SHIFT;
	for (; n->shift != 0; n = child) {
		child = n->slots[slot_of(n, index)];
		if (child == NULL)
			return n->shift / NODE_SHIFT;
	}
	return 0;
}

/* Put a new root on top of the old one, one level higher. */
static void
grow(struct xtree *t, struct xtree_node *top)
{
	unsigned int mark;

	top->shift = t->root->shift + NODE_SHIFT;
	top->count = 1;
	top->slots[0] = t->root;
	for (mark = 0; mark < XTREE_MARKS; mark++)
		if (xtree_marked(t, mark))
			top->marks[mark][0] = 1;
	root_store(t, top);
}

/*
 * Returns -EEXIST if there is an entry, or -ENOMEM if s has less than what
 * xport_xtree_need says; the tree is as it was then.
 */
int
xport_xtree_insert(struct xtree *t, unsigned long index, void *item,
    struct xtree_spare *s)
{
	struct xtree_node *n, *child;
	unsigned int slot;

	if (xport_xtree_need(t, index) > s->count)
		return -ENOMEM;

	if (t->root == NULL) {
		n = xport_xtree_spare_get(s);
		n->shift = shift_for(0, index);
		root_store(t, n);
	}
	while (index > shift_max(t->root->shift))
		grow(t, xport_xtree_spare_get(s));

	for (n = t->root; n->shift != 0; n = child) {
		slot = slot_of(n, index);
		child = n->slots[slot];
		if (child != NULL)
			continue;
		child = xport_xtree_spare_get(s);
		child->shift = n->shift - NODE_SHIFT;
		slot_store(n, slot, child);
		n->count++;
	}

	slot = slot_of(n, index);
	if (n->slots[slot] != NULL)
		return -EEXIST;
	slot_store(n, slot, item);
	n->count++;
	return 0;
}

/*
 * Deletion and marks.
 */

/* Returns the entry; without one the path is of no use. */
static void *
path_find(const struct xtree *t, unsigned long index, struct path *path)
{
	struct xtree_node *n = t->root;

	path->depth = 0;
	if (n == NULL || index > shift_max(n->shift))
		return NULL;
	for (;;) {
		path->node[path->depth++] = n;
		if (n->shift == 0)
			return n->slots[slot_of(n, index)];
		n = n->slots[slot_of(n, index)];
		if (n == NULL)
			return NULL;
	}
}

/* A node has a mark in its parent as long as one of its slots has it. */
static void
path_clear_mark(struct xtree *t, const struct path *path, unsigned long index,
    unsigned int mark)
{
	struct xtree_node *n;
	unsigned int i;

	for (i = path->depth; i-- > 0; ) {
		n = path->node[i];
		mark_write(n, mark, slot_of(n, index), false);
		if (mark_any(n, mark))
			return;
	}
	root_mark_write(t, mark, false);
}

void *
xport_xtree_set_mark(struct xtree *t, unsigned long index, unsigned int mark)
{
	struct path path;
	unsigned int i;
	void *item;

	item = path_find(t, index, &path);
	if (item == NULL)
		return NULL;
	for (i = path.depth; i-- > 0; )
		mark_write(path.node[i], mark, slot_of(path.node[i], index),
		    true);
	root_mark_write(t, mark, true);
	return item;
}

void *
xport_xtree_clear_mark(struct xtree *t, unsigned long index, unsigned int mark)
{
	struct path path;
	void *item;

	item = path_find(t, index, &path);
	if (item != NULL)
		path_clear_mark(t, &path, index, mark);
	return item;
}

bool
xport_xtree_get_mark(const struct xtree *t, unsigned long index,
    unsigned int mark)
{
	const struct xtree_node *n = root_load(t);

	if (n == NULL || index > shift_max(n->shift))
		return false;
	for (; n != NULL; n = slot_load(n, slot_of(n, index))) {
		if (!test_bit(slot_of(n, index), n->marks[mark]))
			return false;
		if (n->shift == 0)
			return true;
	}
	return false;
}

/* Take off the root while it only leads to its first child. */
static void
shrink(struct xtree *t)
{
	struct xtree_node *n;

	while ((n = t->root) != NULL && n->shift != 0 && n->count == 1 &&
	    n->slots[0] != NULL) {
		root_store(t, n->slots[0]);
		node_free(n);
	}
}

void *
xport_xtree_delete(struct xtree *t, unsigned long index)
{
	struct path path;
	struct xtree_node *n;
	unsigned int i, mark;
	void *item;

	item = path_find(t, index, &path);
	if (item == NULL)
		return NULL;
	for (mark = 0; mark < XTREE_MARKS; mark++)
		path_clear_mark(t, &path, index, mark);

	for (i = path.depth; i-- > 0; ) {
		n = path.node[i];
		slot_store(n, slot_of(n, index), NULL);
		if (--n->count > 0)
			break;
		if (i == 0)
			root_store(t, NULL);
		node_free(n);
	}
	shrink(t);
	return item;
}

/* As deep as the tree is high, which is NODE_LEVELS at most. */
static void
free_below(struct xtree_node *n)
{
	unsigned int i;

	if (n->shift != 0)
		for (i = 0; i < NODE_SLOTS; i++)
			if (n->slots[i] != NULL)
				free_below(n->slots[i]);
	node_free(n);
}

void
xport_xtree_destroy(struct xtree *t)
{
	struct xtree_node *n = t->root;

	root_store(t, NULL);
	__atomic_store_n(&t->marks, 0, __ATOMIC_RELAXED);
	if (n != NULL)
		free_below(n);
}
