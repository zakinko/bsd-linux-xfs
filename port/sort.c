/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/sort.h>

static void
swap_bytes(char *a, char *b, size_t size)
{
	unsigned long t;
	char c;

	for (; size >= sizeof(t); size -= sizeof(t)) {
		__builtin_memcpy(&t, a, sizeof(t));
		__builtin_memcpy(a, b, sizeof(t));
		__builtin_memcpy(b, &t, sizeof(t));
		a += sizeof(t);
		b += sizeof(t);
	}
	for (; size > 0; size--) {
		c = *a;
		*a++ = *b;
		*b++ = c;
	}
}

struct heap {
	char		*base;
	size_t		 size;
	cmp_func_t	 cmp;
	swap_func_t	 swap_fn;
};

static void
heap_swap(const struct heap *h, size_t i, size_t j)
{
	char *a = h->base + i * h->size;
	char *b = h->base + j * h->size;

	if (h->swap_fn != NULL)
		h->swap_fn(a, b, (int)h->size);
	else
		swap_bytes(a, b, h->size);
}

/* Is entry i less than entry j? */
static bool
heap_less(const struct heap *h, size_t i, size_t j)
{
	return h->cmp(h->base + i * h->size, h->base + j * h->size) < 0;
}

/* Let entry i sink until neither of its children is larger. */
static void
heap_sink(const struct heap *h, size_t i, size_t n)
{
	size_t child;

	while (i < n / 2) {
		child = 2 * i + 1;
		if (child + 1 < n && heap_less(h, child, child + 1))
			child++;
		if (!heap_less(h, i, child))
			return;
		heap_swap(h, i, child);
		i = child;
	}
}

/*
 * Heap sort, because it needs neither memory nor a deep stack, and an
 * attacker who chooses the entries cannot make it slow.
 */
void
xport_sort(void *base, size_t num, size_t size, cmp_func_t cmp,
    swap_func_t swap_fn)
{
	const struct heap h = { base, size, cmp, swap_fn };
	size_t i;

	for (i = num / 2; i-- > 0; )
		heap_sink(&h, i, num);
	for (i = num; i-- > 1; ) {
		heap_swap(&h, 0, i);
		heap_sink(&h, 0, i);
	}
}
