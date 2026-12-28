/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * patchdev [-u] device patches n
 *
 * Damage a disk in the way number n of the file says, or with -u undo it.  Each
 * line of the file is
 *
 *	n offset old new
 *
 * with old and new in hexadecimal.  savediff.py writes such files.
 */

#include <err.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SECTOR	4096

static int
digit(char c)
{

	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	errx(1, "bad digit '%c'", c);
}

static void
patch(int fd, off_t off, const char *hex)
{
	uint8_t buf[2 * SECTOR];
	const off_t start = off / SECTOR * SECTOR;
	const size_t len = strlen(hex) / 2;
	size_t i;

	if (len > SECTOR)
		errx(1, "patch too long");
	if (pread(fd, buf, sizeof(buf), start) != sizeof(buf))
		err(1, "read at %jd", (intmax_t)start);
	for (i = 0; i < len; i++)
		buf[off - start + i] = digit(hex[2 * i]) << 4 |
		    digit(hex[2 * i + 1]);
	if (pwrite(fd, buf, sizeof(buf), start) != sizeof(buf))
		err(1, "write at %jd", (intmax_t)start);
}

int
main(int argc, char *argv[])
{
	static char old[2 * SECTOR + 1], new[2 * SECTOR + 1];
	unsigned long n, want;
	intmax_t off;
	bool undo = false;
	int c, fd, found = 0;
	FILE *f;

	while ((c = getopt(argc, argv, "u")) != -1) {
		if (c != 'u')
			return 2;
		undo = true;
	}
	argv += optind;
	if (argc - optind != 3)
		return 2;
	want = strtoul(argv[2], NULL, 10);
	if ((fd = open(argv[0], O_RDWR)) == -1)
		err(1, "%s", argv[0]);
	if ((f = fopen(argv[1], "r")) == NULL)
		err(1, "%s", argv[1]);
	while (fscanf(f, "%lu %jd %8192s %8192s", &n, &off, old, new) == 4) {
		if (n != want)
			continue;
		patch(fd, off, undo ? old : new);
		found = 1;
	}
	return !found;
}
