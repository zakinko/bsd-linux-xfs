/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_KOBJECT_H_
#define _PORT_LINUX_KOBJECT_H_

/*
 * XFS publishes statistics and settings as a tree of objects with attributes,
 * each with a function that prints or parses it.  Linux shows them as files.
 * Here the tree is only kept; the system may walk it to offer the attributes
 * its own way.
 */

#include <linux/types.h>

struct kobject;

struct attribute {
	const char	*name;
	umode_t		 mode;
};

struct attribute_group {
	struct attribute **attrs;
};

struct sysfs_ops {
	ssize_t	(*show)(struct kobject *, struct attribute *, char *);
	ssize_t	(*store)(struct kobject *, struct attribute *, const char *,
		    size_t);
};

struct kobj_type {
	void				(*release)(struct kobject *);
	const struct sysfs_ops		*sysfs_ops;
	const struct attribute_group	**default_groups;
};

struct kset {
	int	 dummy;
};

struct kobject {
	const struct kobj_type	*ktype;
	struct kobject		*parent;
	struct kset		*kset;
	char			 name[32];
};

#define VERIFY_OCTAL_PERMISSIONS(mode)	(mode)

#define __ATTR_RO(n)							\
	{ .attr = { .name = #n, .mode = 0444 }, .show = n##_show }
#define __ATTR_WO(n)							\
	{ .attr = { .name = #n, .mode = 0200 }, .store = n##_store }
#define __ATTR_RW(n)							\
	{ .attr = { .name = #n, .mode = 0644 }, .show = n##_show,	\
	    .store = n##_store }

#define ATTRIBUTE_GROUPS(n)						\
static const struct attribute_group n##_group = { .attrs = n##_attrs };	\
static const struct attribute_group *n##_groups[] = { &n##_group, NULL }

/* Attributes fit in a page. */
#define sysfs_emit(buf, ...)	scnprintf(buf, PAGE_SIZE, __VA_ARGS__)
#define sysfs_match_string(tab, s)					\
	xport_match_string(tab, ARRAY_SIZE(tab), s)

#define kobject_init_and_add	xport_kobject_init_and_add
#define kset_create_and_add	xport_kset_create_and_add
#define kset_unregister		xport_kset_unregister

int	 xport_match_string(const char * const *, size_t, const char *);
int	 kobject_init_and_add(struct kobject *, const struct kobj_type *,
	    struct kobject *, const char *, ...)
	    __attribute__((__format__(__printf__, 4, 5)));
struct kset *kset_create_and_add(const char *, const void *, struct kobject *);
void	 kset_unregister(struct kset *);

#define fs_kobj		((struct kobject *)NULL)

/*
 * Whoever walks the tree must keep the mount from going away meanwhile, so
 * the last reference is always the one dropped after kobject_del.
 */
static inline void
kobject_put(struct kobject *k)
{
	k->ktype->release(k);
}

#define kobject_del(k)			((void)(k))
#define sysfs_create_file(k, attr)	((void)(k), (void)(attr), 0)

#endif /* _PORT_LINUX_KOBJECT_H_ */
