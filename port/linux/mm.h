/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_MM_H_
#define _PORT_LINUX_MM_H_

#include <linux/gfp.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <asm/page.h>

#define offset_in_page(p)	((unsigned long)(p) & (PAGE_SIZE - 1))

/*
 * A folio is a naturally aligned piece of memory of a power of two pages.  Its
 * address serves as its handle.  kmalloc aligns only up to a page, which is
 * all xfs_buf.c needs of it.
 */
struct folio;

static inline struct folio *
folio_alloc(gfp_t gfp, unsigned int order)
{
	return (struct folio *)kmalloc(PAGE_SIZE << order, gfp);
}

static inline void *
folio_address(const struct folio *f)
{
	return (void *)(uintptr_t)f;
}

static inline struct folio *
virt_to_folio(const void *p)
{
	return (struct folio *)(uintptr_t)p;
}

static inline void
folio_put(struct folio *f)
{
	kfree(f);
}

static inline unsigned int
get_order(size_t size)
{
	unsigned int order = 0;

	while ((PAGE_SIZE << order) < size)
		order++;
	return order;
}

/* A figure for Linux's reclaim statistics. */
#define mm_account_reclaimed_pages(n)	((void)(n))

/* Buffers are mapped once; there is no second mapping to keep in step. */
#define invalidate_kernel_vmap_range(p, n)	((void)(p))

#endif /* _PORT_LINUX_MM_H_ */
