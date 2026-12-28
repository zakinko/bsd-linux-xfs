/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Change an XFS file system in an image or on a device, through the code that
 * a kernel would run.
 *
 *	xfsrw [-l logdev] [-o options] image recover
 *
 * recover replays the log, as every mount does, and leaves it empty.
 */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tool.h"

struct os_vnode {
	int	 dummy;
};

struct os_mount {
	int	 dummy;
};

static void __attribute__((__noreturn__))
usage(void)
{
	fprintf(stderr,
	    "usage: xfsrw [-l logdev] [-o options] image recover\n");
	exit(2);
}

int
main(int argc, char **argv)
{
	struct os_mount mnt;
	struct tool t;
	int ch;

	tool_name = "xfsrw";
	memset(&t, 0, sizeof(t));
	t.mnt = &mnt;
	while ((ch = getopt(argc, argv, "l:o:")) != -1) {
		switch (ch) {
		case 'l':
			t.logdev = optarg;
			break;
		case 'o':
			t.options = optarg;
			break;
		default:
			usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc != 2 || strcmp(argv[1], "recover") != 0)
		usage();

	tool_start(&t, argv[0]);
	return tool_stop(&t);
}
