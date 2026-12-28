/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/bitops.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/list_sort.h>
#include <linux/llist.h>
#include <linux/rbtree.h>
#include <linux/sort.h>
#include "test.h"

static uint64_t rnd = 2;

void
test_bits(void)
{
	DECLARE_BITMAP(map, 200) = { 0 };
	bool model[200] = { false };
	unsigned long bit, j, start;
	unsigned int n;
	uint64_t v;
	int i, c;

	for (i = 0; i < 20000; i++) {
		bit = test_rand(&rnd) % 200;
		switch (test_rand(&rnd) % 6) {
		case 0:
			set_bit(bit, map);
			model[bit] = true;
			break;
		case 1:
			clear_bit(bit, map);
			model[bit] = false;
			break;
		case 2:
			CHECK(test_and_set_bit(bit, map) == model[bit]);
			model[bit] = true;
			break;
		case 3:
			CHECK(test_and_clear_bit(bit, map) == model[bit]);
			model[bit] = false;
			break;
		case 4:
			__set_bit(bit, map);
			model[bit] = true;
			break;
		default:
			__clear_bit(bit, map);
			model[bit] = false;
		}
		CHECK(test_bit(bit, map) == model[bit]);
		start = test_rand(&rnd) % 210;
		n = test_rand(&rnd) % 201;
		for (j = start; j < n && !model[j]; j++)
			;
		CHECK(find_next_bit(map, n, start) == (start < n ? j : n));
		for (j = start; j < n && model[j]; j++)
			;
		CHECK(find_next_zero_bit(map, n, start) ==
		    (start < n ? j : n));
	}
	j = 0;
	for_each_set_bit(bit, map, 200) {
		for (; j < bit; j++)
			CHECK(!model[j]);
		CHECK(model[j++]);
	}
	for (; j < 200; j++)
		CHECK(!model[j]);
	map[0] = 0xff0f;
	CHECK(find_first_zero_bit(map, 16) == 4);
	CHECK(find_next_zero_bit(map, 16, 8) == 16);

	for (i = 0; i < 1000; i++) {
		v = test_rand(&rnd) >> (test_rand(&rnd) >> 58);
		for (c = 0, j = 0; j < 64; j++)
			c += (v >> j) & 1;
		CHECK((int)hweight64(v) == c);
		CHECK(fls64(v) == (v == 0 ? 0 : ilog2(v) + 1));
	}
	CHECK(hweight32(-1) == 32 && fls(-1) == 32 && fls(0) == 0);
	CHECK(ffs(0) == 0 && ffs(8) == 4 && fls64(1ULL << 63) == 64);
}

struct item {
	int			key;
	int			seq;
	struct list_head	list;
	struct hlist_node	hash;
	struct llist_node	stack;
};

static void
expect(struct list_head *h, const char *want)
{
	char buf[32], *p = buf;
	struct item *it;

	list_for_each_entry(it, h, list)
		*p++ = (char)('0' + it->key);
	*p = '\0';
	CHECK(strcmp(buf, want) == 0);
	p = buf;
	list_for_each_entry_reverse(it, h, list)
		*p++ = (char)('0' + it->key);
	while (p > buf)
		CHECK(*--p == *want++);
	CHECK(*want == '\0');
}

static void
test_list(void)
{
	LIST_HEAD(a);
	LIST_HEAD(b);
	struct list_head *p, *q;
	struct item it[8], *e, *n;
	int i;

	CHECK(list_empty(&a) && list_empty_careful(&a));
	CHECK(list_first_entry_or_null(&a, struct item, list) == NULL);
	CHECK(list_last_entry_or_null(&a, struct item, list) == NULL);
	for (i = 0; i < 8; i++)
		it[i].key = i;
	list_splice_init(&a, &b);
	expect(&b, "");
	list_add(&it[1].list, &a);
	list_add(&it[0].list, &a);
	list_add_tail(&it[2].list, &a);
	expect(&a, "012");
	CHECK(list_first_entry(&a, struct item, list) == &it[0]);
	CHECK(list_first_entry_or_null(&a, struct item, list) == &it[0]);
	CHECK(list_last_entry(&a, struct item, list) == &it[2]);
	CHECK(list_last_entry_or_null(&a, struct item, list) == &it[2]);
	CHECK(list_is_last(&it[2].list, &a) && !list_is_last(&it[1].list, &a));
	CHECK(list_next_entry(&it[0], list) == &it[1]);
	list_move(&it[2].list, &a);
	expect(&a, "201");
	list_move_tail(&it[2].list, &a);
	expect(&a, "012");
	list_add_tail(&it[3].list, &b);
	list_add_tail(&it[4].list, &b);
	list_splice_init(&b, &a);
	expect(&a, "34012");
	expect(&b, "");
	list_add_tail(&it[5].list, &b);
	list_add_tail(&it[6].list, &b);
	list_splice_tail_init(&b, &a);
	expect(&a, "3401256");
	list_del_init(&it[0].list);
	CHECK(list_empty(&it[0].list) && list_empty_careful(&it[0].list));
	list_del(&it[6].list);
	expect(&a, "34125");
	list_replace_init(&a, &b);
	expect(&a, "");
	expect(&b, "34125");
	list_replace_init(&a, &b);
	expect(&b, "");

	for (i = 0; i < 8; i++)
		list_add_tail(&it[i].list, i < 4 ? &a : &b);
	list_splice(&a, &b);
	expect(&b, "01234567");
	INIT_LIST_HEAD(&a);
	list_for_each_entry_safe(e, n, &b, list)
		if (e->key % 2 == 0) {
			list_del(&e->list);
			list_add_tail(&e->list, &a);
		}
	expect(&b, "1357");
	list_splice_tail(&a, &b);
	expect(&b, "13570246");
	i = 0;
	list_for_each_safe(p, q, &b) {
		list_del_init(p);
		i++;
	}
	CHECK(i == 8 && list_empty(&b));
}

static void
test_hlist(void)
{
	struct hlist_head h;
	struct hlist_node *tmp;
	struct item it[4], *e;
	int i;

	INIT_HLIST_HEAD(&h);
	for (i = 0; i < 4; i++) {
		it[i].key = i;
		INIT_HLIST_NODE(&it[i].hash);
		hlist_del_init(&it[i].hash);	/* on no list: nothing */
		hlist_add_head(&it[i].hash, &h);
	}
	i = 3;
	hlist_for_each_entry(e, &h, hash)
		CHECK(e->key == i--);
	CHECK(i == -1);
	hlist_del_init(&it[1].hash);
	hlist_del_init(&it[3].hash);
	i = 2;
	hlist_for_each_entry_safe(e, tmp, &h, hash) {
		CHECK(e->key == i);
		i -= 2;
		hlist_del_init(&e->hash);
	}
	CHECK(i == -2 && h.first == NULL);
}

static void
test_llist(void)
{
	struct llist_head h;
	struct item it[3], *e, *n;
	int i;

	init_llist_head(&h);
	CHECK(llist_empty(&h) && llist_del_all(&h) == NULL);
	for (i = 0; i < 3; i++) {
		it[i].key = i;
		CHECK(llist_add(&it[i].stack, &h) == (i == 0));
	}
	i = 2;
	llist_for_each_entry_safe(e, n, llist_del_all(&h), stack) {
		CHECK(e->key == i--);
		memset(e, 0xff, sizeof(*e));
	}
	CHECK(i == -1 && llist_empty(&h));
}

void
test_lists(void)
{
	test_list();
	test_hlist();
	test_llist();
}

static int
cmp_item(void *priv, const struct list_head *a, const struct list_head *b)
{
	const struct item *x = list_entry(a, struct item, list);
	const struct item *y = list_entry(b, struct item, list);

	++*(int *)priv;
	return x->key - y->key;
}

/* Some of XFS only says whether a is larger. */
static int
greater_item(void *priv, const struct list_head *a, const struct list_head *b)
{
	return cmp_item(priv, a, b) > 0;
}

static void
test_list_sort(void)
{
	struct item it[300], *e, *prev;
	LIST_HEAD(h);
	int i, n, round, calls;

	for (round = 0; round < 400; round++) {
		n = round < 40 ? round : (int)(test_rand(&rnd) % 300);
		INIT_LIST_HEAD(&h);
		for (i = 0; i < n; i++) {
			it[i].key = (int)(test_rand(&rnd) % (round % 50 + 1));
			it[i].seq = i;
			list_add_tail(&it[i].list, &h);
		}
		calls = 0;
		list_sort(&calls, &h, round % 2 ? cmp_item : greater_item);
		CHECK(calls <= n * 10);
		i = 0;
		prev = NULL;
		list_for_each_entry(e, &h, list) {
			CHECK(e->list.prev ==
			    (prev != NULL ? &prev->list : &h));
			CHECK(prev == NULL || prev->key < e->key ||
			    (prev->key == e->key && prev->seq < e->seq));
			prev = e;
			i++;
		}
		CHECK(i == n);
		CHECK(h.prev == (prev != NULL ? &prev->list : &h));
	}
}

static int
cmp_first(const void *a, const void *b)
{
	return cmp_int(*(const unsigned char *)a, *(const unsigned char *)b);
}

static void
swap_odd(void *a, void *b, int size)
{
	unsigned char t[32];

	memcpy(t, a, (size_t)size);
	memcpy(a, b, (size_t)size);
	memcpy(b, t, (size_t)size);
}

static void
test_sort(void)
{
	unsigned char buf[200 * 24], count[256], *p;
	size_t size, n, i, j;
	int round;

	for (round = 0; round < 2000; round++) {
		size = test_rand(&rnd) % 24 + 1;
		n = test_rand(&rnd) % 200;
		memset(count, 0, sizeof(count));
		for (i = 0; i < n; i++) {
			p = buf + i * size;
			p[0] = (unsigned char)(test_rand(&rnd) >> 40);
			count[p[0]]++;
			for (j = 1; j < size; j++)
				p[j] = (unsigned char)(p[0] + j);
		}
		sort(buf, n, size, cmp_first, round % 2 ? swap_odd : NULL);
		for (i = 0; i < n; i++) {
			p = buf + i * size;
			CHECK(i == 0 || p[0] >= p[-(ptrdiff_t)size]);
			for (j = 1; j < size; j++)
				CHECK(p[j] == (unsigned char)(p[0] + j));
			CHECK(count[p[0]]-- > 0);
		}
	}
}

void
test_sorts(void)
{
	test_list_sort();
	test_sort();
}

struct rb_item {
	struct rb_node	node;
	int		key;
	bool		in;
};

static void
rb_put(struct rb_root *root, struct rb_item *it)
{
	struct rb_node **link = &root->rb_node, *parent = NULL;

	while (*link != NULL) {
		parent = *link;
		link = it->key < rb_entry(parent, struct rb_item, node)->key ?
		    &parent->rb_left : &parent->rb_right;
	}
	rb_link_node(&it->node, parent, link);
	rb_insert_color(&it->node, root);
	it->in = true;
}

/* Returns the number of black nodes on each path down. */
static int
rb_check(const struct rb_node *n, const struct rb_node *parent, int *next)
{
	const struct rb_item *it;
	int left, right;

	if (n == NULL)
		return 1;
	CHECK(n->rb_parent == parent);
	CHECK(!n->rb_red || (parent != NULL && !parent->rb_red));
	left = rb_check(n->rb_left, n, next);
	it = container_of(n, struct rb_item, node);
	CHECK(it->in && it->key > *next);
	*next = it->key;
	right = rb_check(n->rb_right, n, next);
	CHECK(left == right);
	return left + (n->rb_red ? 0 : 1);
}

static int
rb_count(const struct rb_node *n)
{
	return n == NULL ? 0 :
	    1 + rb_count(n->rb_left) + rb_count(n->rb_right);
}

void
test_rbtree(void)
{
	static struct rb_item it[500];
	struct rb_root root = RB_ROOT;
	int i, k, last, size, n = 0;

	for (size = 3; size <= 500; size = size * 3 + 1) {
		for (i = 0; i < size; i++)
			it[i].key = i;
		for (i = 0; i < 20000; i++) {
			k = (int)(test_rand(&rnd) % (unsigned int)size);
			if (it[k].in) {
				rb_erase(&it[k].node, &root);
				it[k].in = false;
				n--;
			} else {
				rb_put(&root, &it[k]);
				n++;
			}
			if (size > 50 && i % 16 != 0)
				continue;
			last = -1;
			(void)rb_check(root.rb_node, NULL, &last);
			CHECK(rb_count(root.rb_node) == n);
		}
		for (i = 0; i < size; i++)
			if (it[i].in) {
				rb_erase(&it[i].node, &root);
				it[i].in = false;
				n--;
			}
		CHECK(n == 0 && RB_EMPTY_ROOT(&root));
	}
}
