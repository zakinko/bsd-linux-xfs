/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Say what a file system holds, in the words of os/user/tests/manifest.py, but
 * from a NetBSD kernel.  Sort before comparing.
 *
 *	manifest [-hm] [-s size] [-n files] directory
 *
 * -m reads by way of mmap, and -h by way of file handles, as an NFS server
 * would.  Files longer than size are not read, and after so many files it
 * gives up: a damaged file system may claim anything.
 */

#include <sys/param.h>
#include <sys/extattr.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/stat.h>

#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHUNK		(1024 * 1024)
#define WINDOW		(8 * 1024 * 1024)
#define MAXDEPTH	1000
#define SHOWN_MAX	((MAXDEPTH + 1) * (4 * MAXNAMLEN + 1) + 1)
#define NAMES_MAX	(256 * 1024)

static bool use_mmap, use_handles;
static off_t maxsize = INT64_MAX;
static unsigned long maxfiles = ULONG_MAX, nfiles;
static int errors;
static uint32_t crctab[256];
/*
 * After many renames of directories a path can be too long for a system call,
 * so each is entered, and a file is only known by its name there.  This is
 * where it is from the mount point on, as it is printed.
 */
static char *shown;
static size_t shownlen;

static void
complain(const char *what, const char *path)
{

	fprintf(stderr, "manifest: %s: %s: %s\n", what,
	    shownlen > 0 ? shown : path, strerror(errno));
	errors++;
}

/* CRC-32 with the polynomial of ISO 3309, low bit first. */
static void
crc_init(void)
{
	uint32_t c;
	int i, j;

	for (i = 0; i < 256; i++) {
		c = i;
		for (j = 0; j < 8; j++)
			c = (c >> 1) ^ ((c & 1) ? 0xedb88320U : 0);
		crctab[i] = c;
	}
}

static uint32_t
crc_update(uint32_t c, const void *data, size_t len)
{
	const uint8_t *p = data;

	c = ~c;
	while (len-- > 0)
		c = crctab[(c ^ *p++) & 0xff] ^ (c >> 8);
	return ~c;
}

/* A character as it is printed; returns its length. */
static size_t
name_char(char to[5], unsigned char c)
{

	if (c > ' ' && c < 0x7f && c != '\\')
		return snprintf(to, 5, "%c", c);
	return snprintf(to, 5, "\\%03o", c);
}

static void
put_name(const char *s, size_t len)
{
	char c[5];

	while (len-- > 0) {
		name_char(c, *s++);
		fputs(c, stdout);
	}
}

static void
put_path(void)
{

	fputs(shownlen > 0 ? shown : "/", stdout);
}

/* The names have at most MAXNAMLEN bytes and are at most MAXDEPTH + 1. */
static void
enter_name(const char *s)
{

	shown[shownlen++] = '/';
	for (; *s != '\0'; s++)
		shownlen += name_char(shown + shownlen, *s);
	shown[shownlen] = '\0';
}

static void
leave_name(size_t len)
{

	shownlen = len;
	shown[len] = '\0';
}

/*
 * Contents
 */
static int
crc_mmap(int fd, off_t size, uint32_t *crc)
{
	off_t pos;
	size_t len;
	void *p;

	for (pos = 0; pos < size; pos += len) {
		len = size - pos < WINDOW ? (size_t)(size - pos) : WINDOW;
		p = mmap(NULL, len, PROT_READ, MAP_FILE | MAP_SHARED, fd, pos);
		if (p == MAP_FAILED)
			return -1;
		*crc = crc_update(*crc, p, len);
		if (munmap(p, len) == -1)
			return -1;
	}
	return 0;
}

static int
crc_read(int fd, off_t size, uint32_t *crc)
{
	static char buf[CHUNK];
	off_t pos = 0;
	ssize_t n;

	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		*crc = crc_update(*crc, buf, n);
		pos += n;
	}
	if (n == 0 && pos != size) {
		errno = EFTYPE;
		return -1;
	}
	return n == -1 ? -1 : 0;
}

static int
open_handle(const char *path)
{
	char fh[1024];
	size_t len = sizeof(fh);

	if (getfh(path, fh, &len) == -1)
		return -1;
	return fhopen(fh, len, O_RDONLY);
}

static uint32_t
crc_file(const char *path, off_t size)
{
	uint32_t crc = 0;
	int fd;

	if (size > maxsize) {
		errno = EFBIG;
		complain("size", path);
		return 0;
	}
	fd = use_handles ? open_handle(path) : open(path, O_RDONLY);
	if (fd == -1) {
		complain("open", path);
		return 0;
	}
	if ((use_mmap ? crc_mmap : crc_read)(fd, size, &crc) == -1)
		complain("read", path);
	close(fd);
	return crc;
}

/*
 * Attributes
 */
static void
show_xattr(const char *path, int ns, const char *name)
{
	static char val[65536 + 1];
	ssize_t n;

	n = extattr_get_link(path, ns, name, val, sizeof(val));
	if (n == -1) {
		complain(name, path);
		return;
	}
	printf("x %zd %08x ", n, crc_update(0, val, n));
	put_name(name, strlen(name));
	putchar(' ');
	put_path();
	putchar('\n');
}

static void
show_xattrs(const char *path, int ns)
{
	static char list[NAMES_MAX];
	char name[UINT8_MAX + 1];
	ssize_t n, off;
	uint8_t len;

	n = extattr_list_link(path, ns, NULL, 0);
	if (n > 0) {
		if (n > NAMES_MAX) {
			errno = E2BIG;
			n = -1;
		} else
			n = extattr_list_link(path, ns, list, n);
	}
	if (n == -1) {
		if (errno != EOPNOTSUPP)
			complain("extattr_list", path);
		return;
	}
	for (off = 0; off < n; off += len) {
		len = (uint8_t)list[off++];
		if (len > n - off) {
			errno = EFTYPE;
			complain("extattr_list", path);
			return;
		}
		memcpy(name, list + off, len);
		name[len] = '\0';
		show_xattr(path, ns, name);
	}
}

static char
type_char(mode_t mode)
{

	switch (mode & S_IFMT) {
	case S_IFREG:	return 'f';
	case S_IFDIR:	return 'd';
	case S_IFLNK:	return 'l';
	case S_IFCHR:	return 'c';
	case S_IFBLK:	return 'b';
	case S_IFIFO:	return 'p';
	case S_IFSOCK:	return 's';
	default:	return '?';
	}
}

static void
show(const char *path, const struct stat *st)
{
	const bool dev = S_ISCHR(st->st_mode) || S_ISBLK(st->st_mode);
	char target[PATH_MAX + 1];
	ssize_t n = 0;

	if (S_ISLNK(st->st_mode)) {
		n = readlink(path, target, sizeof(target));
		if (n == -1) {
			complain("readlink", path);
			return;
		}
	}
	printf("%c %04o %u %u %u %ju %jd %jd %jd.%09ld %u,%u %08x ",
	    type_char(st->st_mode), st->st_mode & ALLPERMS, st->st_uid,
	    st->st_gid, st->st_nlink, (uintmax_t)st->st_ino,
	    (intmax_t)st->st_size, (intmax_t)st->st_blocks,
	    (intmax_t)st->st_mtim.tv_sec, st->st_mtim.tv_nsec,
	    dev ? major(st->st_rdev) : 0, dev ? minor(st->st_rdev) : 0,
	    S_ISREG(st->st_mode) ? crc_file(path, st->st_size) : 0);
	put_path();
	if (S_ISLNK(st->st_mode)) {
		printf(" -> ");
		put_name(target, n);
	}
	putchar('\n');
	show_xattrs(path, EXTATTR_NAMESPACE_USER);
	show_xattrs(path, EXTATTR_NAMESPACE_SYSTEM);
}

/*
 * The tree
 */
static void walk(const char *, const struct dirent *, int);

/* What the directory says must be what the file says. */
static void
check_dirent(const char *path, const struct dirent *d, const struct stat *st)
{

	if (d->d_fileno == st->st_ino &&
	    (d->d_type == DT_UNKNOWN || d->d_type == IFTODT(st->st_mode)))
		return;
	errno = EFTYPE;
	complain("not as in the directory", path);
}

static void
walk_dir(const char *path, int depth)
{
	const size_t len = shownlen;
	struct dirent *d;
	DIR *dir;

	if (depth > MAXDEPTH) {
		errno = ELOOP;
		complain("opendir", path);
		return;
	}
	dir = opendir(path);
	if (dir == NULL) {
		complain("opendir", path);
		return;
	}
	/* In a damaged file system ".." may lead elsewhere. */
	while (errno = 0, fchdir(dirfd(dir)) == 0 &&
	    (d = readdir(dir)) != NULL) {
		if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
			continue;
		enter_name(d->d_name);
		walk(d->d_name, d, depth);
		leave_name(len);
	}
	if (errno != 0)
		complain("readdir", path);
	closedir(dir);
}

static void
walk(const char *path, const struct dirent *d, int depth)
{
	struct stat st;

	if (++nfiles > maxfiles)
		errx(1, "too many files");
	if (lstat(path, &st) == -1) {
		complain("lstat", path);
		return;
	}
	if (d != NULL)
		check_dirent(path, d, &st);
	show(path, &st);
	if (S_ISDIR(st.st_mode))
		walk_dir(path, depth + 1);
}

/* One is open for each directory on the way. */
static void
files_allow(void)
{
	struct rlimit r;

	if (getrlimit(RLIMIT_NOFILE, &r) == -1)
		err(1, "getrlimit");
	r.rlim_cur = MIN(r.rlim_max, MAXDEPTH + 64);
	if (setrlimit(RLIMIT_NOFILE, &r) == -1)
		err(1, "setrlimit");
}

int
main(int argc, char *argv[])
{
	int c;

	while ((c = getopt(argc, argv, "hmn:s:")) != -1) {
		switch (c) {
		case 'h':
			use_handles = true;
			break;
		case 'm':
			use_mmap = true;
			break;
		case 'n':
			maxfiles = strtoul(optarg, NULL, 0);
			break;
		case 's':
			maxsize = strtoll(optarg, NULL, 0);
			break;
		default:
			return 2;
		}
	}
	if (optind != argc - 1)
		return 2;
	crc_init();
	files_allow();
	shown = malloc(SHOWN_MAX);
	if (shown == NULL)
		err(1, "malloc");
	shown[0] = '\0';
	walk(argv[optind], NULL, 0);
	if (fflush(stdout) != 0)
		err(1, "stdout");
	return errors != 0;
}
