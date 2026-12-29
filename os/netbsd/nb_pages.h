/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Between nb_pages.c, which changes cached data, and nb_pageio.c, which has
 * it read and written.  See section 3 of NOTES.md.
 *
 * What a page allows, by its state:
 *
 *	clean			nothing is lost with it.  It is mapped for
 *				reading only, as uvm_pagereadonly_p() says.
 *	dirty, PG_RDONLY	some of its blocks may have no space.  Mapped
 *				for reading only.
 *	dirty, not PG_RDONLY	all of it has space.  A process may write to it
 *				without asking.
 *
 * So whoever makes a page dirty sets PG_RDONLY, but for a write fault, which
 * has reserved the space.  If blocks are larger than pages, all pages of a
 * block up to the end of the file are dirty or none is.
 */

#ifndef _OS_NETBSD_NB_PAGES_H_
#define _OS_NETBSD_NB_PAGES_H_

#include "nb_node.h"

#include <uvm/uvm.h>
#include <uvm/uvm_page_array.h>

#define NB_CLUSTER_MAX	(MAXPHYS / MIN_PAGE_SIZE)
#define NB_PROT_READ	(VM_PROT_READ | VM_PROT_EXECUTE)

/* Neighbouring pages, busy while somebody changes them. */
struct nb_window {
	struct vnode	*vp;
	off_t		 start;
	unsigned int	 n;
	struct vm_page	*pg[NB_CLUSTER_MAX];
};

/* What has to be read or written at once: a block or a page. */
static inline off_t
nb_unit(const struct vnode *vp)
{

	return MAX((off_t)1 << vp->v_mount->mnt_fs_bshift, PAGE_SIZE);
}

/* The most that goes into a window or an I/O. */
static inline off_t
nb_span(const struct vnode *vp)
{

	return rounddown(MAXPHYS, nb_unit(vp));
}

/* The end of a range of pages as VOP_PUTPAGES() wants it: 0 for no end. */
static inline off_t
nb_page_end(const struct vnode *vp, int64_t end)
{

	KASSERT(end > 0);	/* 0 would mean all of it */
	return end >= nb_file_vsize(vp->v_mount, INT64_MAX) ? 0 :
	    round_page(end);
}

/* nb_pages.c */
int	 nb_window_get(struct nb_window *, struct vnode *, off_t start,
	    off_t end, bool overwrite);
void	 nb_window_dirty(struct nb_window *, bool writable);
void	 nb_window_put(struct nb_window *);
struct vm_page *nb_page_unbusy_lookup(struct vnode *, off_t);

/* nb_pageio.c */
bool	 nb_memory_short(void);
void	 nb_memory_wait(void);
int	 nb_putpages(struct vnode *, off_t start, off_t end, int flags);
int	 nb_error_take(struct vnode *);
void	 nb_writer_queue(struct vnode *);

#endif /* _OS_NETBSD_NB_PAGES_H_ */
