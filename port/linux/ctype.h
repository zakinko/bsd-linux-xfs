/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_CTYPE_H_
#define _PORT_LINUX_CTYPE_H_

#include <linux/types.h>

/*
 * XFS includes this and uses nothing from it.  These are for port/, and know
 * only ASCII whatever the system thinks of the locale.
 */
static inline bool
xport_isprint(int c)
{
	return c >= 0x20 && c < 0x7f;
}

#endif /* _PORT_LINUX_CTYPE_H_ */
