/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SLAB_H_
#define _PORT_LINUX_SLAB_H_

#include <linux/types.h>
#include <linux/compiler.h>
#include <linux/gfp.h>

/*
 * Memory.  A block is aligned to the largest power of two that divides its
 * size, up to a page, and to 16 at least; that covers any type.  kfree takes
 * NULL, may be called in completion context, and frees what any of the
 * functions here or in vmalloc.h gave.
 *
 * With __GFP_NOFAIL the only failure is a size no machine has.
 */
#define kmalloc		xport_kmalloc
#define kfree		xport_kfree
#define krealloc	xport_krealloc
#define kmemdup		xport_kmemdup
#define kstrdup		xport_kstrdup
#define kasprintf	xport_kasprintf

void	*kmalloc(size_t, gfp_t);
void	 kfree(const void *);
void	*krealloc(const void *, size_t, gfp_t);
void	*kmemdup(const void *, size_t, gfp_t);
char	*kstrdup(const char *, gfp_t);
char	*kasprintf(gfp_t, const char *, ...);	/* as printk formats */

/* n times size, or a size that cannot be had. */
static inline size_t
xport_array_size(size_t n, size_t size)
{
	size_t bytes;

	return __builtin_mul_overflow(n, size, &bytes) ? SIZE_MAX : bytes;
}

#define kzalloc(n, gfp)		kmalloc(n, (gfp) | __GFP_ZERO)

/* Contiguous addresses are all we promise, so the kv kind is the same. */
#define kvmalloc(n, gfp)	kmalloc(n, gfp)
#define kvzalloc(n, gfp)	kzalloc(n, gfp)
#define kvmalloc_array(n, size, gfp)	\
	kmalloc(xport_array_size(n, size), gfp)
#define kvrealloc(p, n, gfp)	krealloc(p, n, gfp)
#define kvfree(p)		kfree(p)

/*
 * By type instead of size.  The argument is a type or an expression that has
 * it, and the flags may be left out.
 */
#define XPORT_GFP_(a, b, ...)	b
#define XPORT_GFP(...)		XPORT_GFP_(0, ##__VA_ARGS__, GFP_KERNEL)

#define kmalloc_obj(t, ...)						\
	((__typeof__(t) *)kmalloc(sizeof(__typeof__(t)),		\
	    XPORT_GFP(__VA_ARGS__)))
#define kzalloc_obj(t, ...)						\
	((__typeof__(t) *)kzalloc(sizeof(__typeof__(t)),		\
	    XPORT_GFP(__VA_ARGS__)))
#define kmalloc_objs(t, n, ...)						\
	((__typeof__(t) *)kmalloc(					\
	    xport_array_size(n, sizeof(__typeof__(t))),			\
	    XPORT_GFP(__VA_ARGS__)))
#define kzalloc_objs(t, n, ...)						\
	((__typeof__(t) *)kzalloc(					\
	    xport_array_size(n, sizeof(__typeof__(t))),			\
	    XPORT_GFP(__VA_ARGS__)))
#define kvzalloc_objs(t, n, ...)	kzalloc_objs(t, n, ##__VA_ARGS__)

/*
 * Blocks of one size.  The constructor runs each time one is handed out.
 */
struct kmem_cache;

#define SLAB_HWCACHE_ALIGN	0x01	/* the rest is advice */
#define SLAB_RECLAIM_ACCOUNT	0x02
#define SLAB_ACCOUNT		0x04

#undef kmem_cache_create
#undef kmem_cache_destroy
#undef kmem_cache_alloc
#undef kmem_cache_free
#define kmem_cache_create	xport_kmem_cache_create
#define kmem_cache_destroy	xport_kmem_cache_destroy
#define kmem_cache_alloc	xport_kmem_cache_alloc
#define kmem_cache_free		xport_kmem_cache_free
#define kmem_cache_zalloc(c, gfp)	kmem_cache_alloc(c, (gfp) | __GFP_ZERO)

struct kmem_cache *kmem_cache_create(const char *, unsigned int, unsigned int,
	    unsigned int, void (*)(void *));
void	 kmem_cache_destroy(struct kmem_cache *);
void	*kmem_cache_alloc(struct kmem_cache *, gfp_t);
void	 kmem_cache_free(struct kmem_cache *, void *);

#endif /* _PORT_LINUX_SLAB_H_ */
