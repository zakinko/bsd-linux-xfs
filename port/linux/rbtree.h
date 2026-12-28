/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_RBTREE_H_
#define _PORT_LINUX_RBTREE_H_

#include <linux/container_of.h>
#include <linux/types.h>

/*
 * Red-black trees.  The caller walks down to where a new entry belongs, ties
 * it there with rb_link_node and has rb_insert_color restore the balance.
 * Readers need the same lock as writers.
 */
#define rb_node		xport_rb_node
#define rb_root		xport_rb_root

struct rb_node {
	struct rb_node	*rb_left;
	struct rb_node	*rb_right;
	struct rb_node	*rb_parent;
	bool		 rb_red;
};

struct rb_root {
	struct rb_node	*rb_node;
};

#undef RB_ROOT
#define RB_ROOT			(struct rb_root) { NULL }
#undef RB_EMPTY_ROOT
#define RB_EMPTY_ROOT(r)	((r)->rb_node == NULL)
#define rb_entry(p, type, m)	container_of(p, type, m)

static inline void
rb_link_node(struct rb_node *n, struct rb_node *parent, struct rb_node **link)
{
	n->rb_left = NULL;
	n->rb_right = NULL;
	n->rb_parent = parent;
	n->rb_red = true;
	*link = n;
}

#define rb_insert_color	xport_rb_insert_color
#define rb_erase	xport_rb_erase
void	xport_rb_insert_color(struct rb_node *n, struct rb_root *root);
void	xport_rb_erase(struct rb_node *n, struct rb_root *root);

#endif /* _PORT_LINUX_RBTREE_H_ */
