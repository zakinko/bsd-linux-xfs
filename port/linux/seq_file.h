/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_SEQ_FILE_H_
#define _PORT_LINUX_SEQ_FILE_H_

/*
 * Text output through a callback of the system's: s_op->show_options writes
 * the mount options into one of these.
 */

#include <linux/types.h>

struct seq_file {
	char	*buf;
	size_t	 size;
	size_t	 count;		/* == size once it did not fit */
};

#define seq_printf	xport_seq_printf
#define seq_puts	xport_seq_puts
#define seq_putc	xport_seq_putc
#define seq_show_option	xport_seq_show_option

void	 seq_printf(struct seq_file *, const char *, ...)
	    __attribute__((__format__(__printf__, 2, 3)));
void	 seq_puts(struct seq_file *, const char *);
void	 seq_putc(struct seq_file *, char);
void	 seq_show_option(struct seq_file *, const char *, const char *);

#endif /* _PORT_LINUX_SEQ_FILE_H_ */
