/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Change an XFS file system in an image or on a device, through the code that
 * a kernel would run.
 *
 *	xfsrw [options] image recover
 *	xfsrw [options] image shell
 *
 * recover replays the log, as every mount does, and leaves it empty.  shell
 * does what it reads from its standard input; see shell.c.
 *
 *	-l logdev	the log is there
 *	-o options	of the mount
 *	-p pages	of data to keep in memory, more or less
 *	-f files	to keep that are not in use
 *	-c		remember writes, for the crash of the shell
 *	-C n,seed	have the power fail after n writes, see os_user.h
 */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "shell.h"

static void __attribute__((__noreturn__))
usage(void)
{
	fprintf(stderr,
	    "usage: xfsrw [-c] [-C writes,seed] [-f files] [-l logdev] "
	    "[-o options] [-p pages] image recover | shell\n");
	exit(2);
}

static void
crash_option(const char *s)
{
	char *end;
	unsigned long n = strtoul(s, &end, 0);

	if (n == 0 || *end != ',')
		usage();
	os_user_crash_after(n, strtoul(end + 1, NULL, 0));
}

int
main(int argc, char **argv)
{
	struct tool t;
	int ch;

	tool_name = "xfsrw";
	memset(&t, 0, sizeof(t));
	t.maxunused = 100;
	while ((ch = getopt(argc, argv, "cC:f:l:o:p:")) != -1) {
		switch (ch) {
		case 'c':
			os_user_bdev_remember();
			break;
		case 'C':
			crash_option(optarg);
			break;
		case 'f':
			t.maxunused = strtoul(optarg, NULL, 0);
			break;
		case 'l':
			t.logdev = optarg;
			break;
		case 'o':
			t.options = optarg;
			break;
		case 'p':
			t.maxpages = strtoul(optarg, NULL, 0);
			break;
		default:
			usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc != 2 || (strcmp(argv[1], "recover") != 0 &&
	    strcmp(argv[1], "shell") != 0))
		usage();

	tool_start(&t, argv[0]);
	if (strcmp(argv[1], "shell") == 0)
		shell_run(&t);
	return tool_stop(&t);
}
