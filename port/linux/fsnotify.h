/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FSNOTIFY_H_
#define _PORT_LINUX_FSNOTIFY_H_

#include <linux/fs.h>

/* The system tells whoever watches a file by itself. */
#define fsnotify_modify(f)	((void)(f))

#endif /* _PORT_LINUX_FSNOTIFY_H_ */
