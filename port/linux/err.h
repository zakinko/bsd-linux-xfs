/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_ERR_H_
#define _PORT_LINUX_ERR_H_

#include <linux/errno.h>
#include <linux/types.h>

/*
 * A pointer that may instead carry a negative errno.  No object lies in the
 * last page of the address space.
 */
#undef MAX_ERRNO
#define MAX_ERRNO	4095

static inline bool
xport_is_err_value(uintptr_t v)
{
	return v >= (uintptr_t)-MAX_ERRNO;
}

static inline void * __must_check
ERR_PTR(long error)
{
	return (void *)(intptr_t)error;
}

static inline long __must_check
PTR_ERR(const void *p)
{
	return (long)(intptr_t)p;
}

static inline bool __must_check
IS_ERR(const void *p)
{
	return unlikely(xport_is_err_value((uintptr_t)p));
}

/* The same error for a function that returns some other pointer. */
static inline void * __must_check
ERR_CAST(const void *p)
{
	return (void *)(uintptr_t)p;
}

#endif /* _PORT_LINUX_ERR_H_ */
