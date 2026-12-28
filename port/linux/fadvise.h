/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FADVISE_H_
#define _PORT_LINUX_FADVISE_H_

/*
 * Nobody can give advice, see generic_fadvise in linux/fs.h.
 */
#undef POSIX_FADV_WILLNEED
#define POSIX_FADV_WILLNEED	3

#endif /* _PORT_LINUX_FADVISE_H_ */
