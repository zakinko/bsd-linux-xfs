/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Read an XFS file system in an image or on a device, through the code that a
 * kernel would run.
 *
 *	xfsread [-n] [-l logdev] [-m size] image ls-R
 *	xfsread ... image sum
 *	xfsread ... image stat path
 *	xfsread ... image cat path
 *
 * sum prints a line for every file and for every extended attribute, to be
 * sorted and compared with what another system has to say:
 *
 *	type mode uid gid nlink ino size blocks mtime rdev crc path [-> target]
 *	x length crc name path
 *
 * where crc is the CRC-32 of the contents (as in zlib), and in names every byte
 * that is not a printing character, and the backslash, is written as three
 * octal digits after a backslash.
 *
 * -n does not look at the log, which may be needed if it is not empty.  Files
 * larger than -m bytes (2^40 if not given) are reported as an error: a damaged
 * file can claim to be 2^63 bytes long, and reading as many zeroes takes ages.
 */

#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <linux/math.h>
#include <linux/minmax.h>

#include "tool.h"

#define CHUNK		(256 * 1024)
#define MAXDEPTH	512

/* What the system keeps for an open file. */
struct os_vnode {
	struct inode	*ip;
};

struct os_mount {
	int	 dummy;
};

struct name {
	struct name	*next;
	uint64_t	 ino;
	size_t		 len;
	char		 str[];
};

struct namelist {
	struct dir_context	 ctx;
	struct name		*first;
	struct name		**lastp;
};

static uint64_t maxsize = (uint64_t)1 << 40;
static char *chunk;

static uint64_t *seen;		/* directories; a table of open addressing */
static size_t nseen, seensize;

/*
 * Files.  An open file has an object of the system's attached.
 */
static int
file_attach(struct os_vnode *vn, struct inode *ip)
{
	int error;

	vn->ip = ip;
	error = xport_inode_attach(ip, vn);
	if (error != 0)
		iput(ip);
	return error;
}

static void
file_close(struct os_vnode *vn)
{
	xport_inode_detach(vn->ip);
	iput(vn->ip);
}

static int
file_open(struct os_vnode *dir, const char *name, size_t len,
    struct os_vnode *vn)
{
	struct inode *ip;
	int error;

	error = xport_lookup(dir->ip, name, len, &ip);
	if (error != 0)
		return error;
	return file_attach(vn, ip);
}

static int
root_open(struct super_block *sb, struct os_vnode *vn)
{
	struct inode *ip = igrab(d_inode(sb->s_root));

	return ip == NULL ? EIO : file_attach(vn, ip);
}

/* n bytes at pos, all within the file, into chunk. */
static int
read_chunk(struct os_vnode *vn, uint64_t pos, size_t n)
{
	struct iomap map;
	uint64_t off, skip;
	size_t done, len;
	int error;

	for (done = 0; done < n; done += len) {
		error = xport_read_map(vn->ip, pos + done, n - done, &map);
		if (error != 0)
			return error;
		off = pos + done - map.offset;
		len = min_t(uint64_t, map.length - off, n - done);
		if (map.type != IOMAP_MAPPED) {
			memset(chunk + done, 0, len);
			continue;
		}
		skip = map.addr + off;
		if (skip % 512 != 0)
			return EIO;
		error = bdev_rw_virt(map.bdev, skip / 512, chunk + done,
		    roundup(len, 512), REQ_OP_READ);
		if (error != 0)
			return -error;
	}
	return 0;
}

static int
read_file(struct os_vnode *vn, int (*fn)(void *, size_t, void *), void *arg)
{
	uint64_t size = i_size_read(vn->ip);
	uint64_t pos;
	size_t n;
	int error;

	if (size > maxsize)
		return EFBIG;
	for (pos = 0; pos < size; pos += n) {
		n = min_t(uint64_t, size - pos, CHUNK);
		error = read_chunk(vn, pos, n);
		if (error == 0)
			error = fn(chunk, n, arg);
		if (error != 0)
			return error;
	}
	return 0;
}

static int
add_crc(void *data, size_t len, void *arg)
{
	uint32_t *c = arg;

	*c = tool_crc(*c, data, len);
	return 0;
}

static int
write_out(void *data, size_t len, void *arg)
{
	return fwrite(data, 1, len, stdout) == len ? 0 : EIO;
}

/*
 * One file
 */
static char
type_char(umode_t mode)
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
print_xattr(struct os_vnode *vn, const char *path, const char *name)
{
	size_t len = XATTR_SIZE_MAX;
	char *val = tool_malloc(len);
	int error;

	error = xport_getxattr(vn->ip, name, val, &len);
	if (error != 0) {
		tool_complain(name, path, error);
	} else {
		printf("x %zu %08x ", len, tool_crc(0, val, len));
		tool_put_name(stdout, name, strlen(name));
		putchar(' ');
		tool_put_name(stdout, path, strlen(path));
		putchar('\n');
	}
	free(val);
}

static void
print_xattrs(struct os_vnode *vn, const char *path)
{
	size_t len = 0, off;
	char *names;
	int error;

	error = xport_listxattr(vn->ip, NULL, &len);
	if (error != 0 || len == 0) {
		if (error != 0)
			tool_complain("listxattr", path, error);
		return;
	}
	names = tool_malloc(len);
	error = xport_listxattr(vn->ip, names, &len);
	if (error != 0)
		tool_complain("listxattr", path, error);
	else
		for (off = 0; off < len; off += strlen(names + off) + 1)
			print_xattr(vn, path, names + off);
	free(names);
}

static void
print_file(struct os_vnode *vn, const char *path, bool contents)
{
	char *target = NULL;
	struct kstat st;
	uint32_t crc = 0;
	int error;

	error = xport_getattr(vn->ip, &st);
	if (error != 0) {
		tool_complain("getattr", path, error);
		return;
	}
	if (S_ISLNK(st.mode))
		error = xport_readlink(vn->ip, &target);
	else if (contents && S_ISREG(st.mode))
		error = read_file(vn, add_crc, &crc);
	if (error != 0) {
		tool_complain("read", path, error);
		return;
	}

	printf("%c %04o %u %u %u %" PRIu64 " %" PRId64 " %" PRIu64
	    " %" PRId64 ".%09ld %u,%u %08x ", type_char(st.mode),
	    st.mode & 07777, st.uid.val, st.gid.val, st.nlink,
	    (uint64_t)st.ino, (int64_t)st.size, (uint64_t)st.blocks,
	    (int64_t)st.mtime.tv_sec, (long)st.mtime.tv_nsec,
	    MAJOR(st.rdev), MINOR(st.rdev), crc);
	tool_put_name(stdout, path, strlen(path));
	if (target != NULL) {
		printf(" -> ");
		tool_put_name(stdout, target, strlen(target));
		kfree(target);
	}
	putchar('\n');
	if (contents)
		print_xattrs(vn, path);
}

/*
 * The tree
 */
static bool
add_name(struct dir_context *ctx, const char *str, int len, loff_t pos,
    u64 ino, unsigned int type)
{
	struct namelist *l = container_of(ctx, struct namelist, ctx);
	struct name *n;

	if ((len == 1 && str[0] == '.') ||
	    (len == 2 && str[0] == '.' && str[1] == '.'))
		return true;
	n = tool_malloc(sizeof(*n) + len + 1);
	n->next = NULL;
	n->ino = ino;
	n->len = len;
	memcpy(n->str, str, len);
	n->str[len] = '\0';
	*l->lastp = n;
	l->lastp = &n->next;
	return true;
}

static bool
seen_insert(uint64_t ino)
{
	size_t i = (ino * 0x9e3779b97f4a7c15ULL) % seensize;

	while (seen[i] != 0) {
		if (seen[i] == ino)
			return false;
		i = (i + 1) % seensize;
	}
	seen[i] = ino;
	nseen++;
	return true;
}

/* Returns false if the directory has been here before. */
static bool
seen_add(uint64_t ino)
{
	uint64_t *old = seen;
	size_t i, oldsize = seensize;

	if (nseen * 2 >= seensize) {
		seensize = seensize * 2 + 1021;
		seen = calloc(seensize, sizeof(*seen));
		if (seen == NULL) {
			fprintf(stderr, "xfsread: out of memory\n");
			exit(2);
		}
		nseen = 0;
		for (i = 0; i < oldsize; i++)
			if (old[i] != 0)
				seen_insert(old[i]);
		free(old);
	}
	return seen_insert(ino);
}

static void	walk(struct os_vnode *, const char *, int, bool);

static void
walk_entry(struct os_vnode *dir, const char *path, const struct name *n,
    int depth, bool contents)
{
	size_t len = strlen(path);
	struct os_vnode vn;
	char *sub;
	int error;

	sub = tool_malloc(len + n->len + 2);
	sprintf(sub, "%s%s%s", path, len > 1 ? "/" : "", n->str);
	error = file_open(dir, n->str, n->len, &vn);
	if (error != 0) {
		tool_complain("open", sub, error);
	} else {
		if (vn.ip->i_ino != n->ino)
			tool_complain("lookup and readdir disagree", sub, EIO);
		walk(&vn, sub, depth + 1, contents);
		file_close(&vn);
	}
	free(sub);
}

static void
walk(struct os_vnode *vn, const char *path, int depth, bool contents)
{
	struct namelist l;
	struct name *n;
	int error;

	print_file(vn, path, contents);
	if (!S_ISDIR(vn->ip->i_mode))
		return;
	if (depth > MAXDEPTH || !seen_add(vn->ip->i_ino)) {
		tool_complain("walk", path, ELOOP);
		return;
	}

	memset(&l, 0, sizeof(l));
	l.ctx.actor = add_name;
	l.lastp = &l.first;
	error = xport_readdir(vn->ip, &l.ctx);
	if (error != 0)
		tool_complain("readdir", path, error);
	while ((n = l.first) != NULL) {
		l.first = n->next;
		walk_entry(vn, path, n, depth, contents);
		free(n);
	}
}

static int
path_open(struct super_block *sb, const char *path, struct os_vnode *vn)
{
	struct os_vnode dir;
	size_t len;
	int error;

	error = root_open(sb, vn);
	while (error == 0) {
		path += strspn(path, "/");
		len = strcspn(path, "/");
		if (len == 0)
			break;
		dir = *vn;
		/* The object goes by its address. */
		xport_inode_detach(dir.ip);
		error = xport_inode_attach(dir.ip, &dir);
		if (error == 0)
			error = file_open(&dir, path, len, vn);
		file_close(&dir);
		path += len;
	}
	return error;
}

/*
 * Commands
 */
static void
do_walk(struct super_block *sb, const char *path, bool contents)
{
	struct os_vnode vn;
	int error;

	error = path_open(sb, path, &vn);
	if (error != 0) {
		tool_complain("open", path, error);
		return;
	}
	walk(&vn, path, 0, contents);
	file_close(&vn);
}

static void
do_file(struct super_block *sb, const char *path, bool cat)
{
	struct os_vnode vn;
	int error;

	error = path_open(sb, path, &vn);
	if (error != 0) {
		tool_complain("open", path, error);
		return;
	}
	if (!cat) {
		print_file(&vn, path, true);
	} else {
		error = S_ISREG(vn.ip->i_mode) ?
		    read_file(&vn, write_out, NULL) : EINVAL;
		if (error != 0)
			tool_complain("read", path, error);
	}
	file_close(&vn);
}

static bool
run(struct super_block *sb, int argc, char **argv)
{
	if (argc == 1 && strcmp(argv[0], "ls-R") == 0)
		do_walk(sb, "/", false);
	else if (argc == 1 && strcmp(argv[0], "sum") == 0)
		do_walk(sb, "/", true);
	else if (argc == 2 && strcmp(argv[0], "stat") == 0)
		do_file(sb, argv[1], false);
	else if (argc == 2 && strcmp(argv[0], "cat") == 0)
		do_file(sb, argv[1], true);
	else
		return false;
	return true;
}

static void __attribute__((__noreturn__))
usage(void)
{
	fprintf(stderr, "usage: xfsread [-n] [-l logdev] [-m size] image "
	    "ls-R | sum | stat path | cat path\n");
	exit(2);
}

int
main(int argc, char **argv)
{
	struct os_mount mnt;
	struct tool t;
	int ch, status;

	tool_name = "xfsread";
	memset(&t, 0, sizeof(t));
	t.readonly = true;
	t.mnt = &mnt;
	while ((ch = getopt(argc, argv, "l:m:n")) != -1) {
		switch (ch) {
		case 'l':
			t.logdev = optarg;
			break;
		case 'm':
			maxsize = strtoull(optarg, NULL, 0);
			break;
		case 'n':
			t.options = "norecovery";
			break;
		default:
			usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc < 2)
		usage();

	chunk = tool_malloc(CHUNK);
	tool_start(&t, argv[0]);
	if (!run(t.sb, argc - 1, argv + 1))
		usage();
	status = tool_stop(&t);
	free(seen);
	free(chunk);
	return status;
}
