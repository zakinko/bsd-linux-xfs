/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_UIO_H_
#define _PORT_LINUX_UIO_H_

#include <linux/types.h>

/* A piece of kernel memory. */
struct kvec {
	void	*iov_base;
	size_t	 iov_len;
};

struct os_uio;		/* belongs to os/<name>; see os_vfs.h */

/*
 * What a program wants to have read or written.  count is what XFS lets it
 * have; the position in the program's memory is kept by the system.
 */
struct iov_iter {
	struct os_uio	*uio;
	size_t		 count;
};

#define iov_iter_count(i)		((i)->count)
#define iov_iter_reexpand(i, n)		((void)((i)->count = (n)))

static inline void
iov_iter_truncate(struct iov_iter *i, u64 n)
{
	if (i->count > n)
		i->count = n;
}

#endif /* _PORT_LINUX_UIO_H_ */
