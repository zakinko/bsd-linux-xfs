/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * mount_xfs -o ro[,option...] special node
 *
 * Options that mount(8) does not know are given to XFS as they are.
 */

#include <sys/param.h>
#include <sys/mount.h>

#include <err.h>
#include <errno.h>
#include <mntopts.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "xfs_args.h"

static const struct mntopt mopts[] = {
	MOPT_STDOPTS,
	MOPT_GETARGS,
	MOPT_NULL
};

static char xfsopts[1024];	/* as much as the kernel takes */

__dead static void
usage(void)
{

	fprintf(stderr, "usage: %s -o ro[,option...] special node\n",
	    getprogname());
	exit(1);
}

static void
add_xfs_option(const char *o)
{

	if ((xfsopts[0] != '\0' &&
	    strlcat(xfsopts, ",", sizeof(xfsopts)) >= sizeof(xfsopts)) ||
	    strlcat(xfsopts, o, sizeof(xfsopts)) >= sizeof(xfsopts))
		errx(1, "too many options");
}

static void
parse_options(char *list, int *flags)
{
	int altflags = 0;
	mntoptparse_t mp;
	char *o;

	getmnt_silent = 1;
	while ((o = strsep(&list, ",")) != NULL) {
		if (*o == '\0')
			continue;
		mp = getmntopts(o, mopts, flags, &altflags);
		if (mp != NULL)
			freemntopts(mp);
		else
			add_xfs_option(o);
	}
}

static void
full_path(const char *path, char *full)
{

	if (realpath(path, full) == NULL)
		err(1, "%s", path);
}

int
main(int argc, char *argv[])
{
	char special[MAXPATHLEN], node[MAXPATHLEN];
	struct xfs_args args;
	int c, flags = 0;

	setprogname(argv[0]);
	while ((c = getopt(argc, argv, "o:")) != -1) {
		if (c != 'o')
			usage();
		parse_options(optarg, &flags);
	}
	argc -= optind;
	argv += optind;
	if (argc != 2)
		usage();

	full_path(argv[0], special);
	full_path(argv[1], node);
	memset(&args, 0, sizeof(args));
	args.fspec = special;
	args.options = xfsopts[0] != '\0' ? xfsopts : NULL;
	if (mount(MOUNT_XFS, node, flags, &args, sizeof(args)) == -1) {
		if (errno == EROFS && (flags & MNT_RDONLY) == 0)
			errx(1, "%s on %s: can only be mounted with -o ro",
			    special, node);
		err(1, "%s on %s", special, node);
	}
	return 0;
}
