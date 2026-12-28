/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Red-black trees, after Cormen, Leiserson, Rivest and Stein, "Introduction
 * to Algorithms", chapter 13.  A missing child counts as black.
 *
 * Every path from the root to a missing child has as many black nodes as any
 * other, and no red node has a red parent.
 */

#include <linux/rbtree.h>

static bool
is_red(const struct rb_node *n)
{
	return n != NULL && n->rb_red;
}

/* Put new where old hangs from its parent.  new may be NULL. */
static void
replace_child(struct rb_root *root, struct rb_node *old, struct rb_node *new)
{
	struct rb_node *parent = old->rb_parent;

	if (parent == NULL)
		root->rb_node = new;
	else if (parent->rb_left == old)
		parent->rb_left = new;
	else
		parent->rb_right = new;
	if (new != NULL)
		new->rb_parent = parent;
}

/* The right child of n comes up and n goes down to the left. */
static void
rotate_left(struct rb_root *root, struct rb_node *n)
{
	struct rb_node *up = n->rb_right;

	replace_child(root, n, up);
	n->rb_right = up->rb_left;
	if (n->rb_right != NULL)
		n->rb_right->rb_parent = n;
	up->rb_left = n;
	n->rb_parent = up;
}

static void
rotate_right(struct rb_root *root, struct rb_node *n)
{
	struct rb_node *up = n->rb_left;

	replace_child(root, n, up);
	n->rb_left = up->rb_right;
	if (n->rb_left != NULL)
		n->rb_left->rb_parent = n;
	up->rb_right = n;
	n->rb_parent = up;
}

/* n has just been linked, and is red. */
void
xport_rb_insert_color(struct rb_node *n, struct rb_root *root)
{
	struct rb_node *parent, *grand, *uncle;
	bool left;

	while ((parent = n->rb_parent) != NULL && parent->rb_red) {
		/* A red node is not the root, so there is a grandparent. */
		grand = parent->rb_parent;
		left = grand->rb_left == parent;
		uncle = left ? grand->rb_right : grand->rb_left;
		if (is_red(uncle)) {
			parent->rb_red = false;
			uncle->rb_red = false;
			grand->rb_red = true;
			n = grand;
			continue;
		}
		if (left) {
			if (n == parent->rb_right) {
				rotate_left(root, parent);
				parent = n;
			}
			rotate_right(root, grand);
		} else {
			if (n == parent->rb_left) {
				rotate_right(root, parent);
				parent = n;
			}
			rotate_left(root, grand);
		}
		parent->rb_red = false;
		grand->rb_red = true;
		break;
	}
	root->rb_node->rb_red = false;
}

/*
 * The paths through n, a child of parent that may be missing, are one black
 * node short.
 */
static void
erase_color(struct rb_root *root, struct rb_node *n, struct rb_node *parent)
{
	struct rb_node *sib;
	bool left;

	while (parent != NULL && !is_red(n)) {
		left = parent->rb_left == n;
		sib = left ? parent->rb_right : parent->rb_left;
		if (sib->rb_red) {
			sib->rb_red = false;
			parent->rb_red = true;
			if (left)
				rotate_left(root, parent);
			else
				rotate_right(root, parent);
			sib = left ? parent->rb_right : parent->rb_left;
		}
		if (!is_red(sib->rb_left) && !is_red(sib->rb_right)) {
			sib->rb_red = true;
			n = parent;
			parent = n->rb_parent;
			continue;
		}
		if (left) {
			if (!is_red(sib->rb_right)) {
				rotate_right(root, sib);
				sib->rb_red = true;
				sib = parent->rb_right;
			}
			sib->rb_red = parent->rb_red;
			parent->rb_red = false;
			sib->rb_right->rb_red = false;
			rotate_left(root, parent);
		} else {
			if (!is_red(sib->rb_left)) {
				rotate_left(root, sib);
				sib->rb_red = true;
				sib = parent->rb_left;
			}
			sib->rb_red = parent->rb_red;
			parent->rb_red = false;
			sib->rb_left->rb_red = false;
			rotate_right(root, parent);
		}
		return;
	}
	if (n != NULL)
		n->rb_red = false;
}

/* next, the one after n and without a left child, takes the place of n. */
static void
take_place(struct rb_root *root, struct rb_node *n, struct rb_node *next)
{
	replace_child(root, n, next);
	next->rb_red = n->rb_red;
	next->rb_left = n->rb_left;
	next->rb_left->rb_parent = next;
	next->rb_right = n->rb_right;
	if (next->rb_right != NULL)
		next->rb_right->rb_parent = next;
}

void
xport_rb_erase(struct rb_node *n, struct rb_root *root)
{
	struct rb_node *gone, *child, *parent;
	bool was_red;

	/* gone is the one that leaves its place in the shape of the tree. */
	gone = n;
	if (n->rb_left != NULL && n->rb_right != NULL)
		for (gone = n->rb_right; gone->rb_left != NULL; )
			gone = gone->rb_left;

	child = gone->rb_left != NULL ? gone->rb_left : gone->rb_right;
	parent = gone->rb_parent;
	was_red = gone->rb_red;
	replace_child(root, gone, child);
	if (gone != n) {
		take_place(root, n, gone);
		if (parent == n)
			parent = gone;
	}
	if (!was_red)
		erase_color(root, child, parent);
}
