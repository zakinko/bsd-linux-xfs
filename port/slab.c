/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Memory.  os_free wants the size and kfree does not have it, so it has to be
 * kept somewhere.
 *
 * Small blocks have a header in front.  Where the block must be aligned to
 * more than 16 bytes, it starts at the alignment and what is before it is
 * wasted, apart from the header.
 *
 * Blocks of a page or more, and those from vmalloc, have whole pages to
 * themselves, and their size is in a table.  Only addresses at the start of a
 * page are ever looked up there.
 */

#include "os.h"
#include "report.h"
#include <linux/printk.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/spinlock.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>

#define PAGE_BYTES	((size_t)1 << OS_PAGE_SHIFT)
#define MIN_ALIGN	((size_t)16)
#define MAX_BYTES	(SIZE_MAX / 2)

/* What kmalloc(0) gives: not NULL, and nothing may be stored there. */
#define NO_BYTES	((void *)MIN_ALIGN)

struct block_header {
	size_t		size;		/* as asked for */
	uint32_t	offset;		/* from what os_alloc gave */
	uint32_t	magic;
};

#define BLOCK_MAGIC	0x78666b6dU
#define BLOCK_FREE	0x66726565U

_Static_assert(sizeof(struct block_header) <= MIN_ALIGN, "header too big");

struct big_block {
	struct big_block	*next;
	const void		*addr;
	size_t			 size;
	bool			 vmalloc;
};

#define BIG_SHIFT	8

static struct {
	spinlock_t		 lock;
	struct big_block	*first;
} big_table[1U << BIG_SHIFT];

int
xport_gfp_to_os(gfp_t gfp)
{
	const struct task_struct *t = xport_current_or_null();
	unsigned int pf = t != NULL ? t->flags : 0;
	int flags = 0;

	if (!(gfp & __GFP_DIRECT_RECLAIM))
		flags |= OS_M_NOSLEEP;
	if (!(gfp & __GFP_FS) || (pf & (PF_MEMALLOC_NOFS | PF_MEMALLOC)))
		flags |= OS_M_NOFS;
	if (gfp & __GFP_ZERO)
		flags |= OS_M_ZERO;
	return flags;
}

/*
 * os_alloc, and again if the caller cannot do without.
 */
static void *
get_memory(size_t size, gfp_t gfp)
{
	int flags = xport_gfp_to_os(gfp);
	void *p;

	while ((p = os_alloc(size, flags)) == NULL) {
		if (!(gfp & __GFP_NOFAIL) || (flags & OS_M_NOSLEEP))
			return NULL;
		xport_memory_wait();
	}
	return p;
}

/*
 * The largest power of two that divides the size, from 16 to a page.  The
 * alignment a type asks for always divides the size of the type.
 */
static size_t
natural_align(size_t size)
{
	size_t align = size & -size;

	if (align < MIN_ALIGN)
		return MIN_ALIGN;
	return align < PAGE_BYTES ? align : PAGE_BYTES;
}

static size_t
round_up_pow2(size_t n)
{
	size_t p = 1;

	while (p < n)
		p <<= 1;
	return p;
}

/*
 * How much to get for a small block.  os.h aligns a power of two to its own
 * size, so that is what to get if 16 is not enough.
 */
static size_t
small_total(size_t size, size_t align)
{

	return align == MIN_ALIGN ? align + size : round_up_pow2(align + size);
}

static struct block_header *
small_header(const void *p)
{
	struct block_header *h;

	h = (struct block_header *)((uintptr_t)p - MIN_ALIGN);
	if (h->magic != BLOCK_MAGIC)
		os_panic("kfree or krealloc of %p, which %s", p,
		    h->magic == BLOCK_FREE ? "is free" : "kmalloc never gave");
	return h;
}

static void *
small_alloc(size_t size, gfp_t gfp)
{
	size_t align = natural_align(size);
	struct block_header *h;
	char *base, *p;

	base = get_memory(small_total(size, align), gfp);
	if (base == NULL)
		return NULL;
	p = base + align;
	h = (struct block_header *)(void *)(p - MIN_ALIGN);
	h->size = size;
	h->offset = (uint32_t)align;
	h->magic = BLOCK_MAGIC;
	return p;
}

static void
small_free(const void *p)
{
	struct block_header *h = small_header(p);
	size_t align = h->offset;

	h->magic = BLOCK_FREE;
	os_free((char *)(uintptr_t)p - align, small_total(h->size, align));
}

static unsigned int
big_hash(const void *p)
{
	uint64_t key = (uintptr_t)p >> OS_PAGE_SHIFT;

	return (unsigned int)((key * 0x9e3779b97f4a7c15ULL) >>
	    (64 - BIG_SHIFT));
}

static bool
starts_page(const void *p)
{

	return ((uintptr_t)p & (PAGE_BYTES - 1)) == 0;
}

static size_t
whole_pages(size_t size)
{

	return (size + PAGE_BYTES - 1) & ~(PAGE_BYTES - 1);
}

static struct big_block **
big_find(const void *p)
{
	struct big_block **bp = &big_table[big_hash(p)].first;

	while (*bp != NULL && (*bp)->addr != p)
		bp = &(*bp)->next;
	return bp;
}

/*
 * A copy of the entry for a block.  Returns false if there is none.
 */
static bool
big_lookup(const void *p, struct big_block *copy)
{
	spinlock_t *lock = &big_table[big_hash(p)].lock;
	struct big_block *b;

	if (p == NULL || !starts_page(p))
		return false;
	spin_lock(lock);
	b = *big_find(p);
	if (b != NULL)
		*copy = *b;
	spin_unlock(lock);
	return b != NULL;
}

static void *
big_alloc(size_t size, gfp_t gfp, bool vmalloc)
{
	struct big_block *b;
	unsigned int i;
	void *p;

	b = get_memory(sizeof(*b), gfp);
	if (b == NULL)
		return NULL;
	p = get_memory(whole_pages(size), gfp);
	if (p == NULL) {
		os_free(b, sizeof(*b));
		return NULL;
	}
	if (!starts_page(p))
		os_panic("os_alloc gave %p for whole pages", p);
	b->addr = p;
	b->size = size;
	b->vmalloc = vmalloc;
	i = big_hash(p);
	spin_lock(&big_table[i].lock);
	b->next = big_table[i].first;
	big_table[i].first = b;
	spin_unlock(&big_table[i].lock);
	return p;
}

/*
 * Returns false if it is not in the table.
 */
static bool
big_free(const void *p)
{
	spinlock_t *lock = &big_table[big_hash(p)].lock;
	struct big_block **bp, *b;

	if (!starts_page(p))
		return false;
	spin_lock(lock);
	bp = big_find(p);
	b = *bp;
	if (b != NULL)
		*bp = b->next;
	spin_unlock(lock);
	if (b == NULL)
		return false;
	os_free((void *)(uintptr_t)p, whole_pages(b->size));
	os_free(b, sizeof(*b));
	return true;
}

static bool
is_small(size_t size)
{

	return size < PAGE_BYTES &&
	    small_total(size, natural_align(size)) <= PAGE_BYTES;
}

void *
kmalloc(size_t size, gfp_t gfp)
{

	if (size == 0)
		return NO_BYTES;
	if (size > MAX_BYTES)
		return NULL;
	if (is_small(size))
		return small_alloc(size, gfp);
	return big_alloc(size, gfp, false);
}

void *
__vmalloc(size_t size, gfp_t gfp)
{

	if (size == 0 || size > MAX_BYTES)
		return NULL;
	return big_alloc(size, gfp, true);
}

void
kfree(const void *p)
{

	if (p == NULL || p == NO_BYTES)
		return;
	if (!big_free(p))
		small_free(p);
}

bool
is_vmalloc_addr(const void *p)
{
	struct big_block b;

	return big_lookup(p, &b) && b.vmalloc;
}

static size_t
block_size(const void *p)
{
	struct big_block b;

	if (p == NULL || p == NO_BYTES)
		return 0;
	return big_lookup(p, &b) ? b.size : small_header(p)->size;
}

/*
 * On failure the old block is still there.  With __GFP_ZERO what is new in
 * the larger block is clear.
 */
void *
krealloc(const void *old, size_t size, gfp_t gfp)
{
	size_t had = block_size(old);
	void *p;

	if (size != 0 && size == had)
		return (void *)(uintptr_t)old;
	p = kmalloc(size, gfp);
	if (p == NULL)
		return NULL;
	if (had != 0 && size != 0)
		memcpy(p, old, had < size ? had : size);
	kfree(old);
	return p;
}

void *
kmemdup(const void *from, size_t size, gfp_t gfp)
{
	void *p = kmalloc(size, gfp);

	if (p != NULL && size != 0)
		memcpy(p, from, size);
	return p;
}

char *
kstrdup(const char *s, gfp_t gfp)
{

	return s == NULL ? NULL : kmemdup(s, strlen(s) + 1, gfp);
}

char *
kasprintf(gfp_t gfp, const char *fmt, ...)
{
	va_list ap;
	char *p;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if (n < 0)
		return NULL;
	p = kmalloc((size_t)n + 1, gfp);
	if (p == NULL)
		return NULL;
	va_start(ap, fmt);
	(void)vsnprintf(p, (size_t)n + 1, fmt, ap);
	va_end(ap);
	return p;
}

/*
 * Caches.  The size is known, so a header is only needed for an alignment
 * that os_alloc does not promise.
 */
struct kmem_cache {
	size_t		 size;
	size_t		 align;
	void		(*ctor)(void *);
	unsigned long	 used;
	char		 name[32];
};

struct kmem_cache *
kmem_cache_create(const char *name, unsigned int size, unsigned int align,
    unsigned int flags, void (*ctor)(void *))
{
	struct kmem_cache *c;

	if (size == 0 || (align & (align - 1)) != 0 || align > PAGE_BYTES)
		return NULL;
	c = kzalloc_obj(*c, GFP_KERNEL);
	if (c == NULL)
		return NULL;
	c->size = size;
	c->align = align > MIN_ALIGN ? align : MIN_ALIGN;
	/* A type with a member that starts a cache line is such a multiple. */
	if ((flags & SLAB_HWCACHE_ALIGN) && size % XPORT_CACHE_LINE == 0 &&
	    c->align < XPORT_CACHE_LINE)
		c->align = XPORT_CACHE_LINE;
	c->ctor = ctor;
	(void)snprintf(c->name, sizeof(c->name), "%s", name);
	return c;
}

void
kmem_cache_destroy(struct kmem_cache *c)
{
	unsigned long used;

	if (c == NULL)
		return;
	used = __atomic_load_n(&c->used, __ATOMIC_ACQUIRE);
	if (used != 0)
		xport_report("cache %s destroyed with %lu objects in use",
		    c->name, used);
	kfree(c);
}

static size_t
cache_total(const struct kmem_cache *c)
{

	return c->align == MIN_ALIGN ? c->size : c->size + c->align;
}

/*
 * Leave room for a header, go on to the next multiple of the alignment, and
 * note in the header how far that was.
 */
static void *
cache_place(const struct kmem_cache *c, void *base)
{
	struct block_header *h;
	uintptr_t p;

	if (c->align == MIN_ALIGN)
		return base;
	p = ((uintptr_t)base + MIN_ALIGN + c->align - 1) & ~(c->align - 1);
	h = (struct block_header *)(p - MIN_ALIGN);
	h->size = c->size;
	h->offset = (uint32_t)(p - (uintptr_t)base);
	h->magic = BLOCK_MAGIC;
	return (void *)p;
}

static void *
cache_base(const struct kmem_cache *c, void *p)
{

	if (c->align == MIN_ALIGN)
		return p;
	return (char *)p - small_header(p)->offset;
}

void *
kmem_cache_alloc(struct kmem_cache *c, gfp_t gfp)
{
	void *p = get_memory(cache_total(c), gfp);

	if (p == NULL)
		return NULL;
	p = cache_place(c, p);
	(void)__atomic_fetch_add(&c->used, 1, __ATOMIC_RELAXED);
	if (c->ctor != NULL)
		c->ctor(p);
	return p;
}

void
kmem_cache_free(struct kmem_cache *c, void *p)
{

	if (p == NULL)
		return;
	os_free(cache_base(c, p), cache_total(c));
	(void)__atomic_fetch_sub(&c->used, 1, __ATOMIC_RELEASE);
}
