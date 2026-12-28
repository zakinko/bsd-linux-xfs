/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include "os.h"
#include "waitlist.h"
#include <linux/spinlock.h>

static void
waitlist_append(struct xport_waitlist *wl, struct xport_waiter *w)
{

	if (wl->last == NULL)
		wl->first = w;
	else
		wl->last->next = w;
	wl->last = w;
}

void
xport_waitlist_sleep(struct xport_waitlist *wl, struct spinlock *lock,
    bool writer)
{
	struct xport_waiter w = { .writer = writer };

	os_cv_init(&w.cv, "xfswait");
	waitlist_append(wl, &w);
	while (!w.served)
		os_cv_wait(&w.cv, &lock->os);
	os_cv_destroy(&w.cv);
}

void
xport_waitlist_serve(struct xport_waitlist *wl)
{
	struct xport_waiter *w = wl->first;

	wl->first = w->next;
	if (wl->first == NULL)
		wl->last = NULL;
	w->served = true;
	os_cv_signal(&w->cv);
}
