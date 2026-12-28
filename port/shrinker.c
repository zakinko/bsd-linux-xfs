/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * From os_reclaim to Linux's shrinkers.
 */

#include "os.h"
#include <linux/shrinker.h>
#include <linux/printk.h>
#include <linux/slab.h>
#include <linux/sched.h>

#define DEFAULT_BATCH	128UL

/*
 * XFS looks at gfp_mask to see whether it may write things back from here.
 */
static void
control_init(struct shrink_control *sc)
{
	const struct task_struct *t = xport_current_or_null();

	*sc = (struct shrink_control){ .gfp_mask = GFP_KERNEL };
	if (t != NULL && (t->flags & (PF_MEMALLOC_NOFS | PF_MEMALLOC)))
		sc->gfp_mask = GFP_NOFS;
}

static unsigned long
shrinker_count(void *arg)
{
	struct shrinker *s = arg;
	struct shrink_control sc;

	control_init(&sc);
	return s->count_objects(s, &sc);
}

static unsigned long
add_up_to(unsigned long a, unsigned long b, unsigned long max)
{

	return a >= max || b > max - a ? max : a + b;
}

/*
 * One call of scan_objects.  Returns false if it is no use going on.
 */
static bool
scan_batch(struct shrinker *s, unsigned long *want, unsigned long batch,
    unsigned long *freed)
{
	struct shrink_control sc;
	unsigned long n;

	control_init(&sc);
	sc.nr_to_scan = *want < batch ? *want : batch;
	sc.nr_scanned = sc.nr_to_scan;
	n = s->scan_objects(s, &sc);
	if (n == SHRINK_STOP)
		return false;
	*freed = add_up_to(*freed, n, __LONG_MAX__);
	*want -= sc.nr_scanned < *want ? sc.nr_scanned : *want;
	return sc.nr_scanned != 0;
}

/*
 * XFS sets a batch to say that less than that is not worth a call, so small
 * requests add up until there are enough of them.
 */
static unsigned long
shrinker_scan(void *arg, unsigned long want)
{
	struct shrinker *s = arg;
	unsigned long batch = s->batch > 0 ? (unsigned long)s->batch :
	    DEFAULT_BATCH;
	unsigned long have = shrinker_count(s);
	unsigned long freed = 0;

	if (have == 0)
		return 0;
	want = add_up_to(want,
	    __atomic_exchange_n(&s->left, 0, __ATOMIC_RELAXED),
	    have > __LONG_MAX__ ? have : 2 * have);
	while (want >= batch || want >= have) {
		if (want == 0 || !scan_batch(s, &want, batch, &freed))
			break;
	}
	(void)__atomic_fetch_add(&s->left, want, __ATOMIC_RELAXED);
	return freed;
}

struct shrinker *
shrinker_alloc(unsigned int flags, const char *fmt, ...)
{
	char name[64];
	struct shrinker *s;
	va_list ap;

	(void)flags;
	va_start(ap, fmt);
	(void)vsnprintf(name, sizeof(name), fmt, ap);
	va_end(ap);
	s = kzalloc_obj(*s, GFP_KERNEL);
	if (s == NULL)
		return NULL;
	s->name = kstrdup(name, GFP_KERNEL);
	if (s->name == NULL) {
		kfree(s);
		return NULL;
	}
	return s;
}

/*
 * XFS does not expect this to fail, and it works without: then the memory
 * just stays in use.
 */
void
shrinker_register(struct shrinker *s)
{

	s->os = os_reclaim_register(s->name, shrinker_count, shrinker_scan, s);
}

void
shrinker_free(struct shrinker *s)
{

	if (s == NULL)
		return;
	if (s->os != NULL)
		os_reclaim_unregister(s->os);
	kfree(s->name);
	kfree(s);
}
