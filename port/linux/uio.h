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

#endif /* _PORT_LINUX_UIO_H_ */
