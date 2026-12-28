/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The tree of statistics and settings.  See linux/kobject.h.
 */

#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/string.h>

static struct kset xport_kset;

int
kobject_init_and_add(struct kobject *k, const struct kobj_type *t,
    struct kobject *parent, const char *fmt, ...)
{
	va_list ap;

	k->ktype = t;
	k->parent = parent;
	va_start(ap, fmt);
	vsnprintf(k->name, sizeof(k->name), fmt, ap);
	va_end(ap);
	return 0;
}

struct kset *
kset_create_and_add(const char *name, const void *ops, struct kobject *parent)
{
	return &xport_kset;
}

void
kset_unregister(struct kset *ks)
{
}

/* s may end in a newline, as somebody has typed it. */
int
xport_match_string(const char * const *tab, size_t n, const char *s)
{
	size_t i, len = strlen(s);

	if (len > 0 && s[len - 1] == '\n')
		len--;
	for (i = 0; i < n; i++) {
		if (tab[i] != NULL && strlen(tab[i]) == len &&
		    memcmp(tab[i], s, len) == 0)
			return i;
	}
	return -EINVAL;
}
