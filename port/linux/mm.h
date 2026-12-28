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
 * xfs_buf.c allocates its memory as folios.  There one is a naturally aligned
 * piece of a power of two pages, and its address serves as its handle.
 * kmalloc aligns only up to a page, which is all xfs_buf.c needs of it.
 *
 * To xfs_aops.c a folio is a piece of cached data on its way to the disk; see
 * struct xport_wb in xport.h.  Only there does it have these members.
 */
struct address_space;
struct xport_wb;

struct folio {
	struct address_space	*mapping;
	loff_t			 pos;		/* in the file */
	size_t			 size;
	struct xport_wb		*wb;
};

#define folio_next_pos(f)	((f)->pos + (loff_t)(f)->size)
#define folio_size(f)		((f)->size)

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

/*
 * Mapped files.  The system deals with page faults itself, and only asks XFS
 * before a page may be written to, see xport_write_fault.
 */
struct file;
struct page;
struct vm_fault;
struct vm_operations_struct;

typedef unsigned int vm_fault_t;

#define VM_FAULT_LOCKED		0x1
#define VM_FAULT_SIGBUS		0x2
#define VM_FAULT_NOPAGE		0x4
#define VM_FAULT_FALLBACK	0x8
#define VM_FAULT_NEEDDSYNC	0x10
#define VM_FAULT_ERROR		0x20	/* vm_fault.error says which */

#define VM_SHARED		0x1
#define FAULT_FLAG_WRITE	0x1

struct vm_area_struct {
	struct file				*vm_file;
	const struct vm_operations_struct	*vm_ops;
	unsigned int				 vm_flags;
};

struct vm_fault {
	struct vm_area_struct	*vma;
	unsigned int		 flags;
	struct page		*page;		/* NULL */
	struct page		*cow_page;	/* NULL */
	loff_t			 pos;
	size_t			 len;
	int			 error;		/* negative, or 0 */
	int			(*ready)(void *);	/* xport_write_fault */
	void			*arg;
};

struct vm_operations_struct {
	vm_fault_t	(*fault)(struct vm_fault *);
	vm_fault_t	(*huge_fault)(struct vm_fault *, unsigned int);
	vm_fault_t	(*map_pages)(struct vm_fault *, pgoff_t, pgoff_t);
	vm_fault_t	(*page_mkwrite)(struct vm_fault *);
	vm_fault_t	(*pfn_mkwrite)(struct vm_fault *);
};

struct vm_area_desc {
	struct file				*file;
	const struct vm_operations_struct	*vm_ops;
};

#define page_folio(p)			((struct folio *)(p))
#define vma_desc_set_flags(d, bit)	((void)(d))

static inline vm_fault_t
vmf_fs_error(int error)
{
	return error == 0 ? VM_FAULT_LOCKED : VM_FAULT_ERROR;
}

static inline vm_fault_t
filemap_fault(struct vm_fault *vmf)
{
	return VM_FAULT_SIGBUS;		/* never called */
}

#define filemap_map_pages	NULL

#endif /* _PORT_LINUX_MM_H_ */
