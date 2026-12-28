/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_CRC32C_H_
#define _PORT_LINUX_CRC32C_H_

#include <linux/types.h>

/*
 * Go on with a CRC32c.  Nothing is inverted, at the start or at the end:
 * that is left to the caller.
 */
#define crc32c	xport_crc32c
u32	xport_crc32c(u32 crc, const void *p, size_t len);

/* The version in C, also when the system has a faster one; for tests. */
u32	xport_crc32c_table(u32 crc, const void *p, size_t len);

#endif /* _PORT_LINUX_CRC32C_H_ */
