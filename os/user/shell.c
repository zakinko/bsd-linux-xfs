/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * System calls for a program at the other end of a pipe.
 *
 * Each line is "thread operation argument ...", and is answered with "thread
 * error result ...", where error is an errno or 0.  thread is a number less
 * than NTHREADS; what is asked of different threads is done at the same time,
 * and the answers come in any order.  In strings a byte that is not a letter,
 * digit or one of "-._/" is written as % and two hexadecimal digits.  A path
 * that starts with @ is a file held open by "hold".  Numbers are decimal, or
 * as in C.
 *
 * The data that is written follows from a number, see pattern().
 */

#include <inttypes.h>
#include <stdlib.h>
#include <unistd.h>

#include <linux/kdev_t.h>
#include <linux/minmax.h>

#include "shell.h"

#define NTHREADS	32
#define MAXARGS		12
#define MAXLINE		200000		/* an attribute of 64k in hex */
#define NHELD		64
#define NPATTERN	65536U

struct request {
	struct request	*next;
	unsigned int	 thread;
	int		 argc;
	char		*argv[MAXARGS];
	char		 line[];
};

struct worker {
	struct tool	*t;
	os_spin_t	 lock;
	os_cv_t		 cv;
	struct request	*first;
	struct request	**lastp;
	bool		 stop;
	bool		 started;
	os_thread_t	 thread;
	struct os_vnode	*held[NHELD];	/* open files of this thread */
};

/* What a request says when it has worked. */
struct answer {
	char		 str[128];
};

static struct worker workers[NTHREADS];
static unsigned char pattern_bytes[NPATTERN * 2];

/*
 * Data.  Two pieces that begin with different numbers, or at different places,
 * are different.
 */
static void
pattern_init(void)
{
	uint32_t x = 1;
	unsigned int i;

	for (i = 0; i < NPATTERN; i++) {
		x = x * 1103515245U + 12345U;
		pattern_bytes[i] = pattern_bytes[i + NPATTERN] = x >> 16;
	}
}

static char *
pattern(unsigned long seed, size_t len)
{
	char *p = tool_malloc(len + 1);
	size_t done, n;

	seed = seed * 4099 % NPATTERN;
	for (done = 0; done < len; done += n) {
		n = min_t(size_t, len - done, NPATTERN);
		memcpy(p + done, pattern_bytes + seed, n);
	}
	return p;
}

/*
 * Arguments
 */
static long long
num(const char *s)
{

	return strtoll(s, NULL, 0);
}

static int
hex(char c)
{

	if (c >= '0' && c <= '9')
		return c - '0';
	return (c | 0x20) - 'a' + 10;
}

/* In place.  Returns the length, as there may be zeroes in it. */
static size_t
unquote(char *s)
{
	char *to = s, *start = s;

	for (; *s != '\0'; s++) {
		if (*s == '%' && s[1] != '\0' && s[2] != '\0') {
			*to++ = hex(s[1]) << 4 | hex(s[2]);
			s += 2;
		} else {
			*to++ = *s;
		}
	}
	*to = '\0';
	return to - start;
}

static struct os_vnode **
held(struct worker *w, const char *arg)
{

	return &w->held[(unsigned long)num(arg) % NHELD];
}

static int
open_path(struct worker *w, const char *path, struct os_vnode **vnp)
{

	if (path[0] != '@')
		return tool_open(w->t, path, vnp);
	*vnp = *held(w, path + 1);
	if (*vnp == NULL)
		return EBADF;
	vn_ref(*vnp);
	return 0;
}

/* The directory a path is in, and the last name. */
static int
open_parent(struct worker *w, char *path, struct os_vnode **dirp,
    const char **namep)
{
	char *slash = strrchr(path, '/');

	if (slash == NULL)
		return EINVAL;
	*slash = '\0';
	*namep = slash + 1;
	return tool_open(w->t, path, dirp);
}

/*
 * Operations on names
 */
static int
made(struct os_vnode *dir, int error, struct inode *ip)
{
	struct os_vnode *vn;

	if (error == 0)
		error = vn_get(dir->mnt, ip, &vn);
	if (error == 0)
		vn_put(vn);
	return error;
}

/* mknod path mode major minor */
static int
do_mknod(struct worker *w, char **argv, struct answer *a)
{
	struct inode *ip = NULL;
	struct os_vnode *dir;
	const char *name;
	int error;

	error = open_parent(w, argv[1], &dir, &name);
	if (error != 0)
		return error;
	error = xport_create(dir->ip, name, strlen(name), num(argv[2]),
	    MKDEV(num(argv[3]), num(argv[4])), &ip);
	error = made(dir, error, ip);
	vn_put(dir);
	return error;
}

/* symlink path target */
static int
do_symlink(struct worker *w, char **argv, struct answer *a)
{
	struct inode *ip = NULL;
	struct os_vnode *dir;
	const char *name;
	int error;

	error = open_parent(w, argv[1], &dir, &name);
	if (error != 0)
		return error;
	error = xport_symlink(dir->ip, name, strlen(name), argv[2], &ip);
	error = made(dir, error, ip);
	vn_put(dir);
	return error;
}

/* link file path */
static int
do_link(struct worker *w, char **argv, struct answer *a)
{
	struct os_vnode *vn, *dir;
	const char *name;
	int error;

	error = open_path(w, argv[1], &vn);
	if (error != 0)
		return error;
	error = open_parent(w, argv[2], &dir, &name);
	if (error == 0) {
		error = xport_link(dir->ip, name, strlen(name), vn->ip);
		vn_put(dir);
	}
	vn_put(vn);
	return error;
}

static int
remove_name(struct worker *w, char *path, bool isdir)
{
	struct os_vnode *dir;
	const char *name;
	int error;

	error = open_parent(w, path, &dir, &name);
	if (error != 0)
		return error;
	error = xport_remove(dir->ip, name, strlen(name), isdir);
	vn_put(dir);
	return error;
}

static int
do_unlink(struct worker *w, char **argv, struct answer *a)
{

	return remove_name(w, argv[1], false);
}

static int
do_rmdir(struct worker *w, char **argv, struct answer *a)
{

	return remove_name(w, argv[1], true);
}

/* rename from to flags */
static int
do_rename(struct worker *w, char **argv, struct answer *a)
{
	struct os_vnode *from, *to;
	const char *fname, *tname;
	int error;

	error = open_parent(w, argv[1], &from, &fname);
	if (error != 0)
		return error;
	error = open_parent(w, argv[2], &to, &tname);
	if (error == 0) {
		error = xport_rename(from->ip, fname, strlen(fname), to->ip,
		    tname, strlen(tname), num(argv[3]));
		vn_put(to);
	}
	vn_put(from);
	return error;
}

/*
 * Operations on a file.  They are given it open, and the arguments after it.
 */

/* setattr file what value: size, mode, uid, gid, mtime or atime (seconds) */
static int
file_setattr(struct os_vnode *vn, char **argv, struct answer *a)
{
	long long v = num(argv[1]);
	struct iattr ia;

	memset(&ia, 0, sizeof(ia));
	if (strcmp(argv[0], "size") == 0) {
		ia.ia_valid = ATTR_SIZE;
		ia.ia_size = v;
	} else if (strcmp(argv[0], "mode") == 0) {
		ia.ia_valid = ATTR_MODE;
		ia.ia_mode = (vn->ip->i_mode & S_IFMT) | v;
	} else if (strcmp(argv[0], "uid") == 0) {
		ia.ia_valid = ATTR_UID;
		ia.ia_vfsuid.val = v;
	} else if (strcmp(argv[0], "gid") == 0) {
		ia.ia_valid = ATTR_GID;
		ia.ia_vfsgid.val = v;
	} else if (strcmp(argv[0], "mtime") == 0) {
		ia.ia_valid = ATTR_MTIME | ATTR_MTIME_SET;
		ia.ia_mtime.tv_sec = v;
	} else if (strcmp(argv[0], "atime") == 0) {
		ia.ia_valid = ATTR_ATIME | ATTR_ATIME_SET;
		ia.ia_atime.tv_sec = v;
	} else {
		return EINVAL;
	}
	return xport_setattr(vn->ip, &ia);
}

/*
 * write file pos len seed flags present: present is how much of the program's
 * memory is really there.  The answer is how much was written, and where.
 */
static int
file_write(struct os_vnode *vn, char **argv, struct answer *a)
{
	size_t len = num(argv[1]), done;
	char *data = pattern(num(argv[2]), len);
	struct os_uio uio = { .base = data, .left = num(argv[4]) };
	loff_t pos = num(argv[0]);
	int error;

	xport_inode_open_write(vn->ip);
	error = xport_write(vn->ip, &uio, &pos, len, num(argv[3]), &done);
	xport_inode_close_write(vn->ip);
	free(data);
	snprintf(a->str, sizeof(a->str), "%zu %" PRId64, done, (int64_t)pos);
	return error;
}

/* store file pos len seed: write by way of a mapping */
static int
file_store(struct os_vnode *vn, char **argv, struct answer *a)
{
	size_t len = num(argv[1]);
	char *data = pattern(num(argv[2]), len);
	int error = vn_store(vn, num(argv[0]), data, len);

	free(data);
	return error;
}

/* read file pos len: the answer is the length and the CRC */
static int
file_read(struct os_vnode *vn, char **argv, struct answer *a)
{
	size_t len = num(argv[1]), done;
	char *data = tool_malloc(len + 1);
	struct os_uio uio = { .base = data, .left = len };
	loff_t pos = num(argv[0]);
	int error;

	error = xport_read(vn->ip, &uio, &pos, len, &done);
	snprintf(a->str, sizeof(a->str), "%zu %08x", done,
	    tool_crc(0, data, done));
	free(data);
	return error;
}

/* fallocate file mode pos len */
static int
file_fallocate(struct os_vnode *vn, char **argv, struct answer *a)
{

	return xport_fallocate(vn->ip, num(argv[0]), num(argv[1]),
	    num(argv[2]));
}

/* seek file pos data */
static int
file_seek(struct os_vnode *vn, char **argv, struct answer *a)
{
	loff_t pos = num(argv[0]);
	int error = xport_seek(vn->ip, &pos, num(argv[1]) != 0);

	snprintf(a->str, sizeof(a->str), "%" PRId64, (int64_t)pos);
	return error;
}

/* fsync file dataonly */
static int
file_fsync(struct os_vnode *vn, char **argv, struct answer *a)
{

	return xport_fsync(vn->ip, 0, OS_VN_EOF, num(argv[0]) != 0);
}

/* setxattr file name flags value */
static int
file_setxattr(struct os_vnode *vn, char **argv, struct answer *a)
{
	size_t len = unquote(argv[2]);

	return xport_setxattr(vn->ip, argv[0], argv[2], len, num(argv[1]));
}

static int
file_rmxattr(struct os_vnode *vn, char **argv, struct answer *a)
{

	return xport_setxattr(vn->ip, argv[0], NULL, 0, 0);
}

/* stat file: mode, links, uid, gid, size, blocks */
static int
file_stat(struct os_vnode *vn, char **argv, struct answer *a)
{
	struct kstat st;
	int error = xport_getattr(vn->ip, &st);

	snprintf(a->str, sizeof(a->str), "%o %u %u %u %" PRId64 " %" PRIu64,
	    st.mode, st.nlink, st.uid.val, st.gid.val, (int64_t)st.size,
	    (uint64_t)st.blocks);
	return error;
}

static int
file_readlink(struct os_vnode *vn, char **argv, struct answer *a)
{
	char *target;
	int error = xport_readlink(vn->ip, &target);

	if (error == 0) {
		snprintf(a->str, sizeof(a->str), "%zu %08x", strlen(target),
		    tool_crc(0, target, strlen(target)));
		kfree(target);
	}
	return error;
}

struct counter {
	struct dir_context	 ctx;
	unsigned long		 n;
};

static bool
count_name(struct dir_context *ctx, const char *name, int len, loff_t pos,
    u64 ino, unsigned int type)
{

	container_of(ctx, struct counter, ctx)->n++;
	return true;
}

/* readdir file: how many names there are, with "." and ".." */
static int
file_readdir(struct os_vnode *vn, char **argv, struct answer *a)
{
	struct counter c = { .ctx.actor = count_name };
	int error = xport_readdir(vn->ip, &c.ctx);

	snprintf(a->str, sizeof(a->str), "%lu", c.n);
	return error;
}

/* close file: what a system does at the last close after writing */
static int
file_close(struct os_vnode *vn, char **argv, struct answer *a)
{

	xport_release(vn->ip, true);
	return 0;
}

/* A look at a file after an operation on it. */
static int
look_after(struct os_vnode *vn, const char *what, int error)
{
	int64_t pos = vn_unbacked(vn);

	if (pos < 0)
		return error;
	fprintf(stderr, "WARNING: inode %" PRIu64 " after %s = %d: space is "
	    "reserved at %" PRId64 " of %" PRId64 ", and has no data\n",
	    (uint64_t)vn->ip->i_ino, what, error, pos,
	    (int64_t)i_size_read(vn->ip));
	return ENOTRECOVERABLE;
}

/* clone from pos to pos len */
static int
do_clone(struct worker *w, char **argv, struct answer *a)
{
	struct os_vnode *from, *to;
	int error;

	error = open_path(w, argv[1], &from);
	if (error != 0)
		return error;
	error = open_path(w, argv[3], &to);
	if (error == 0) {
		error = xport_clone(from->ip, num(argv[2]), to->ip,
		    num(argv[4]), num(argv[5]));
		error = look_after(to, "clone", error);
		vn_put(to);
	}
	vn_put(from);
	return error;
}

/* hold number file; without a file, let go */
static int
do_hold(struct worker *w, char **argv, struct answer *a)
{
	struct os_vnode **p = held(w, argv[1]), *vn;
	int error;

	error = open_path(w, argv[2], &vn);
	if (error != 0)
		return error;
	if (*p != NULL)
		vn_put(*p);
	*p = vn;
	return 0;
}

static int
do_drop(struct worker *w, char **argv, struct answer *a)
{
	struct os_vnode **p = held(w, argv[1]);

	if (*p == NULL)
		return EBADF;
	vn_put(*p);
	*p = NULL;
	return 0;
}

/*
 * The mount
 */
static int
do_sync(struct worker *w, char **argv, struct answer *a)
{

	return xport_sync(w->t->sb);
}

/* statfs: blocks, free blocks, files, free files */
static int
do_statfs(struct worker *w, char **argv, struct answer *a)
{
	struct kstatfs st;
	int error = xport_statfs(w->t->sb, &st);

	snprintf(a->str, sizeof(a->str),
	    "%" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64,
	    (uint64_t)st.f_blocks, (uint64_t)st.f_bfree, (uint64_t)st.f_files,
	    (uint64_t)st.f_ffree);
	return error;
}

/* forget: let go of all files nobody uses, and have XFS do so as well */
static int
do_forget(struct worker *w, char **argv, struct answer *a)
{

	mnt_forget(&w->t->mnt);
	(void)os_user_reclaim(1000);
	return 0;
}

/* pager: pages written by the thread that frees memory, and left by it */
static int
do_pager(struct worker *w, char **argv, struct answer *a)
{
	struct os_mount *m = &w->t->mnt;

	os_spin_enter(&m->lock);
	snprintf(a->str, sizeof(a->str), "%lu %lu", m->pager_wrote,
	    m->pager_left);
	os_spin_exit(&m->lock);
	return 0;
}

static int
do_crash(struct worker *w, char **argv, struct answer *a)
{

	os_user_crash(num(argv[1]));
}

struct op {
	const char	*name;
	int		 argc;		/* with the name */
	int		(*fn)(struct worker *, char **, struct answer *);
	int		(*file)(struct os_vnode *, char **, struct answer *);
};

static const struct op ops[] = {
	{ "mknod",	5, do_mknod, NULL },
	{ "symlink",	3, do_symlink, NULL },
	{ "link",	3, do_link, NULL },
	{ "unlink",	2, do_unlink, NULL },
	{ "rmdir",	2, do_rmdir, NULL },
	{ "rename",	4, do_rename, NULL },
	{ "clone",	6, do_clone, NULL },
	{ "hold",	3, do_hold, NULL },
	{ "drop",	2, do_drop, NULL },
	{ "sync",	1, do_sync, NULL },
	{ "statfs",	1, do_statfs, NULL },
	{ "forget",	1, do_forget, NULL },
	{ "pager",	1, do_pager, NULL },
	{ "crash",	2, do_crash, NULL },
	{ "setattr",	4, NULL, file_setattr },
	{ "write",	7, NULL, file_write },
	{ "store",	5, NULL, file_store },
	{ "read",	4, NULL, file_read },
	{ "fallocate",	5, NULL, file_fallocate },
	{ "seek",	4, NULL, file_seek },
	{ "fsync",	3, NULL, file_fsync },
	{ "setxattr",	5, NULL, file_setxattr },
	{ "rmxattr",	3, NULL, file_rmxattr },
	{ "stat",	2, NULL, file_stat },
	{ "readlink",	2, NULL, file_readlink },
	{ "readdir",	2, NULL, file_readdir },
	{ "close",	2, NULL, file_close },
	{ NULL,		0, NULL, NULL }
};

static int
file_op(struct worker *w, const struct op *op, char **argv, struct answer *a)
{
	struct os_vnode *vn;
	int error;

	error = open_path(w, argv[1], &vn);
	if (error != 0)
		return error;
	error = look_after(vn, op->name, op->file(vn, argv + 2, a));
	vn_put(vn);
	return error;
}

static int
perform(struct worker *w, struct request *r, struct answer *a)
{
	const struct op *op;
	int i, last;

	for (op = ops; op->name != NULL; op++)
		if (strcmp(op->name, r->argv[0]) == 0 && op->argc == r->argc)
			break;
	if (op->name == NULL)
		return ENOSYS;
	/* setxattr needs to know the length of its value */
	last = op->file == file_setxattr ? r->argc - 1 : r->argc;
	for (i = 1; i < last; i++)
		(void)unquote(r->argv[i]);
	return op->fn != NULL ? op->fn(w, r->argv, a) :
	    file_op(w, op, r->argv, a);
}

/*
 * Threads
 */
static struct request *
worker_take(struct worker *w)
{
	struct request *r;

	os_spin_enter(&w->lock);
	while (w->first == NULL && !w->stop)
		os_cv_wait(&w->cv, &w->lock);
	r = w->first;
	if (r != NULL) {
		w->first = r->next;
		if (w->first == NULL)
			w->lastp = &w->first;
	}
	os_spin_exit(&w->lock);
	return r;
}

static void
worker_main(void *arg)
{
	struct worker *w = arg;
	struct request *r;
	struct answer a;
	unsigned int i;
	int error;

	while ((r = worker_take(w)) != NULL) {
		memset(&a, 0, sizeof(a));
		error = perform(w, r, &a);
		printf("%u %d %s\n", r->thread, error, a.str);
		fflush(stdout);
		free(r);
	}
	for (i = 0; i < NHELD; i++)
		if (w->held[i] != NULL)
			vn_put(w->held[i]);
}

static void
worker_start(struct tool *t, struct worker *w)
{

	w->t = t;
	os_spin_init(&w->lock, "worker");
	os_cv_init(&w->cv, "worker");
	w->lastp = &w->first;
	w->started = true;
	tool_check("thread", os_thread_create(&w->thread, worker_main, w,
	    "worker"));
}

static void
worker_stop(struct worker *w)
{

	os_spin_enter(&w->lock);
	w->stop = true;
	os_cv_signal(&w->cv);
	os_spin_exit(&w->lock);
	os_thread_join(&w->thread);
	os_cv_destroy(&w->cv);
	os_spin_destroy(&w->lock);
}

static struct request *
parse(const char *line)
{
	struct request *r = tool_malloc(sizeof(*r) + strlen(line) + 1);
	char *s, *save = NULL;

	strcpy(r->line, line);
	r->next = NULL;
	r->argc = 0;
	r->thread = NTHREADS;
	s = strtok_r(r->line, " \n", &save);
	if (s != NULL)
		r->thread = num(s);
	while (r->argc < MAXARGS &&
	    (s = strtok_r(NULL, " \n", &save)) != NULL)
		r->argv[r->argc++] = s;
	if (r->thread < NTHREADS && r->argc > 0)
		return r;
	free(r);
	return NULL;
}

static void
dispatch(struct tool *t, struct request *r)
{
	struct worker *w = &workers[r->thread];

	if (!w->started)
		worker_start(t, w);
	os_spin_enter(&w->lock);
	*w->lastp = r;
	w->lastp = &r->next;
	os_cv_signal(&w->cv);
	os_spin_exit(&w->lock);
}

void
shell_run(struct tool *t)
{
	char *line = tool_malloc(MAXLINE);
	struct request *r;
	unsigned int i;

	pattern_init();
	while (fgets(line, MAXLINE, stdin) != NULL) {
		r = parse(line);
		if (r == NULL)
			tool_complain("cannot understand", line, EINVAL);
		else
			dispatch(t, r);
	}
	for (i = 0; i < NTHREADS; i++)
		if (workers[i].started)
			worker_stop(&workers[i]);
	free(line);
}
