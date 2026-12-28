/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What the programs that use an XFS file system have in common.
 */

#ifndef _OS_USER_TOOL_H_
#define _OS_USER_TOOL_H_

#include <stdio.h>

#include "os_user.h"
#include "vnode.h"

extern const char	*tool_name;	/* for messages */

/* A mounted image. */
struct tool {
	struct super_block	*sb;
	struct os_bdev		*bdev;
	const char		*options;	/* of the mount, or NULL */
	const char		*logdev;	/* or NULL */
	bool			 readonly;
	unsigned int		 maxpages;	/* of data, or 0 */
	unsigned int		 maxunused;	/* files to keep */
	struct os_mount		 mnt;
};

/*
 * Mount and unmount.  Whatever goes wrong with the first ends the program
 * with a message and the status 1, or 3 if memory was lost on the way.
 * tool_stop returns the exit status, which is 1 as well if tool_complain was
 * ever called.
 */
void	 tool_start(struct tool *, const char *image);
int	 tool_stop(struct tool *);

void	 tool_complain(const char *what, const char *path, int error);
void	 tool_check(const char *what, int error);
void	*tool_malloc(size_t);

/* Find a file by its path from the root. */
int	 tool_open(struct tool *, const char *path, struct os_vnode **);
void	 tool_put_name(FILE *, const char *, size_t);

/* CRC-32 as in zlib; starts with 0.  Not before tool_start. */
uint32_t tool_crc(uint32_t, const void *, size_t);

#endif /* _OS_USER_TOOL_H_ */
