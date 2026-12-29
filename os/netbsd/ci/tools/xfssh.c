/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * System calls for a program at the other end of a connection, in the words
 * of os/user/shell.c, but made to a NetBSD kernel.
 *
 *	xfssh directory
 *
 * Each line is "thread operation argument ...", and is answered with "thread
 * error result ...".  Paths start at the directory, and @number is a file held
 * open.  What NetBSD has no system call for is answered with ENOSYS.
 */

#include <sys/types.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <sys/xattr.h>

#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NTHREADS	32
#define MAXARGS		12
#define MAXLINE		200000		/* an attribute of 64k in hex */
#define NHELD		64
#define NPATTERN	65536U

/* What os/user/shell.c calls them. */
#define MODE_PUNCH_KEEP	3
#define WRITE_APPEND	1
#define WRITE_DSYNC	2
#define WRITE_SYNC	4

struct request {
	struct request	*next;
	unsigned int	 thread;
	int		 argc;
	char		*argv[MAXARGS];
	char		 line[];
};

struct worker {
	pthread_mutex_t	 lock;
	pthread_cond_t	 cv;
	struct request	*first;
	struct request	**lastp;
	bool		 stop;
	bool		 started;
	pthread_t	 thread;
	int		 held[NHELD];		/* a descriptor and one */
	sigjmp_buf	 fault;
	volatile sig_atomic_t storing;
};

struct answer {
	char		 str[128];
};

/* A file by its name or, if there is none, by its descriptor. */
struct target {
	int		 fd;
	char		 path[PATH_MAX];
};

static const char *top;
static struct worker workers[NTHREADS];
static pthread_key_t self;
static unsigned char pattern_bytes[NPATTERN * 2];

static void *
must_alloc(size_t len)
{
	void *p = calloc(1, len);

	if (p == NULL)
		err(1, "calloc");
	return p;
}

/*
 * Data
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

static void
pattern(char *p, unsigned long seed, size_t len)
{
	size_t done, n;

	seed = seed * 4099 % NPATTERN;
	for (done = 0; done < len; done += n) {
		n = MIN(len - done, NPATTERN);
		memcpy(p + done, pattern_bytes + seed, n);
	}
}

/* CRC-32 with the polynomial of ISO 3309, low bit first. */
static uint32_t
crc(const char *data, size_t len)
{
	uint32_t c = 0xffffffffU;
	int i;

	while (len-- > 0) {
		c ^= (unsigned char)*data++;
		for (i = 0; i < 8; i++)
			c = (c >> 1) ^ ((c & 1) ? 0xedb88320U : 0);
	}
	return ~c;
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

static int
result(int r)
{

	return r == -1 ? errno : 0;
}

static int
make_path(char *path, const char *name)
{

	if (snprintf(path, PATH_MAX, "%s%s", top, name) >= PATH_MAX)
		return ENAMETOOLONG;
	return 0;
}

static int *
held(struct worker *w, const char *arg)
{

	return &w->held[(unsigned long)num(arg) % NHELD];
}

static int
find(struct worker *w, const char *arg, struct target *t)
{

	t->fd = -1;
	if (arg[0] != '@')
		return make_path(t->path, arg);
	t->fd = *held(w, arg + 1) - 1;
	return t->fd == -1 ? EBADF : 0;
}

/*
 * A new descriptor, which is closed again after the operation.  The name may be
 * that of a FIFO, and nobody is at its other end to wait for.
 */
static int
open_target(const struct target *t, int flags, int *fdp)
{

	*fdp = t->fd != -1 ? dup(t->fd) :
	    open(t->path, flags | O_NOFOLLOW | O_NONBLOCK);
	return result(*fdp);
}

/*
 * Operations on names
 */

/* mknod path mode major minor */
static int
do_mknod(struct worker *w, char **argv, struct answer *a)
{
	const mode_t mode = num(argv[2]);
	char path[PATH_MAX];
	int error, fd;

	error = make_path(path, argv[1]);
	if (error != 0)
		return error;
	switch (mode & S_IFMT) {
	case S_IFREG:
		fd = open(path, O_CREAT | O_EXCL | O_RDWR, mode & ALLPERMS);
		if (fd == -1)
			return errno;
		return result(close(fd));
	case S_IFDIR:
		return result(mkdir(path, mode & ALLPERMS));
	case S_IFIFO:
		return result(mkfifo(path, mode & ALLPERMS));
	default:
		return result(mknod(path, mode,
		    makedev(num(argv[3]), num(argv[4]))));
	}
}

static int
do_symlink(struct worker *w, char **argv, struct answer *a)
{
	char path[PATH_MAX];
	int error = make_path(path, argv[1]);

	return error != 0 ? error : result(symlink(argv[2], path));
}

static int
do_link(struct worker *w, char **argv, struct answer *a)
{
	char from[PATH_MAX], to[PATH_MAX];

	if (make_path(from, argv[1]) != 0 || make_path(to, argv[2]) != 0)
		return ENAMETOOLONG;
	return result(linkat(AT_FDCWD, from, AT_FDCWD, to, 0));
}

static int
do_unlink(struct worker *w, char **argv, struct answer *a)
{
	char path[PATH_MAX];
	int error = make_path(path, argv[1]);

	return error != 0 ? error : result(unlink(path));
}

static int
do_rmdir(struct worker *w, char **argv, struct answer *a)
{
	char path[PATH_MAX];
	int error = make_path(path, argv[1]);

	return error != 0 ? error : result(rmdir(path));
}

static int
do_rename(struct worker *w, char **argv, struct answer *a)
{
	char from[PATH_MAX], to[PATH_MAX];

	if (num(argv[3]) != 0)
		return ENOSYS;
	if (make_path(from, argv[1]) != 0 || make_path(to, argv[2]) != 0)
		return ENAMETOOLONG;
	return result(rename(from, to));
}

/*
 * Attributes
 */
static int
set_size(const struct target *t, off_t size)
{

	return result(t->fd != -1 ? ftruncate(t->fd, size) :
	    truncate(t->path, size));
}

static int
set_owner(const struct target *t, uid_t uid, gid_t gid)
{

	return result(t->fd != -1 ? fchown(t->fd, uid, gid) :
	    lchown(t->path, uid, gid));
}

/* The one of the two that is not asked for stays. */
static int
set_time(const struct target *t, bool mtime, time_t sec)
{
	struct timespec ts[2];

	memset(ts, 0, sizeof(ts));
	ts[mtime].tv_sec = sec;
	ts[!mtime].tv_nsec = UTIME_OMIT;
	return result(t->fd != -1 ? futimens(t->fd, ts) :
	    utimensat(AT_FDCWD, t->path, ts, AT_SYMLINK_NOFOLLOW));
}

/* setattr file what value */
static int
file_setattr(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	const long long v = num(argv[1]);

	if (strcmp(argv[0], "size") == 0)
		return set_size(t, v);
	if (strcmp(argv[0], "mode") == 0)
		return result(t->fd != -1 ? fchmod(t->fd, v) :
		    lchmod(t->path, v));
	if (strcmp(argv[0], "uid") == 0)
		return set_owner(t, v, (gid_t)-1);
	if (strcmp(argv[0], "gid") == 0)
		return set_owner(t, (uid_t)-1, v);
	if (strcmp(argv[0], "mtime") == 0)
		return set_time(t, true, v);
	if (strcmp(argv[0], "atime") == 0)
		return set_time(t, false, v);
	return EINVAL;
}

/* stat file: mode, links, uid, gid, size, blocks */
static int
file_stat(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	struct stat st;

	if ((t->fd != -1 ? fstat(t->fd, &st) : lstat(t->path, &st)) == -1)
		return errno;
	snprintf(a->str, sizeof(a->str), "%o %ju %u %u %jd %jd",
	    (unsigned int)st.st_mode, (uintmax_t)st.st_nlink, st.st_uid,
	    st.st_gid, (intmax_t)st.st_size, (intmax_t)st.st_blocks);
	return 0;
}

/* setxattr file name flags value */
static int
file_setxattr(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	const size_t len = unquote(argv[2]);
	const int flags = num(argv[1]);

	return result(t->fd != -1 ?
	    fsetxattr(t->fd, argv[0], argv[2], len, flags) :
	    lsetxattr(t->path, argv[0], argv[2], len, flags));
}

static int
file_rmxattr(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{

	return result(t->fd != -1 ? fremovexattr(t->fd, argv[0]) :
	    lremovexattr(t->path, argv[0]));
}

static int
file_readdir(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	unsigned long n = 0;
	int error, fd;
	DIR *dir;

	error = open_target(t, O_RDONLY | O_DIRECTORY, &fd);
	if (error != 0)
		return error;
	dir = fdopendir(fd);
	if (dir == NULL) {
		error = errno;
		(void)close(fd);
		return error;
	}
	errno = 0;
	while (readdir(dir) != NULL)
		n++;
	error = errno;
	(void)closedir(dir);
	snprintf(a->str, sizeof(a->str), "%lu", n);
	return error;
}

/*
 * Data
 */
static int
write_flags(int flags)
{

	return ((flags & WRITE_APPEND) != 0 ? O_APPEND : 0) |
	    ((flags & WRITE_DSYNC) != 0 ? O_DSYNC : 0) |
	    ((flags & WRITE_SYNC) != 0 ? O_SYNC : 0);
}

/* Write len bytes, of which only the first present are in memory. */
static int
write_present(int fd, off_t pos, size_t len, unsigned long seed, bool append,
    size_t present, struct answer *a)
{
	const size_t page = sysconf(_SC_PAGESIZE);
	const size_t size = roundup2(present, page), all = size + len + page;
	char *map, *data;
	ssize_t done;
	int error = 0;

	/* PaX lets nobody have more rights later than at first. */
	map = mmap(NULL, all, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE,
	    -1, 0);
	if (map == MAP_FAILED)
		return errno;
	if (mprotect(map + size, all - size, PROT_NONE) == -1)
		err(1, "mprotect");
	data = map + size - present;
	pattern(data, seed, present);
	done = append ? write(fd, data, len) : pwrite(fd, data, len, pos);
	if (done == -1)
		error = errno;
	else
		pos = append ? lseek(fd, 0, SEEK_CUR) : pos + done;
	(void)munmap(map, all);
	snprintf(a->str, sizeof(a->str), "%zd %jd", done, (intmax_t)pos);
	return error;
}

/*
 * write file pos len seed flags present: answers how much was written, and
 * where.  A file held open knows nothing of flags, so it gets a new name.
 */
static int
file_write(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	const int flags = num(argv[3]);
	int error, fd;

	error = open_target(t, O_RDWR | write_flags(flags), &fd);
	if (error != 0)
		return error;
	if (t->fd != -1 && (flags & WRITE_APPEND) != 0)
		(void)fcntl(fd, F_SETFL, O_APPEND | O_NONBLOCK);
	error = write_present(fd, num(argv[0]), num(argv[1]), num(argv[2]),
	    (flags & WRITE_APPEND) != 0, num(argv[4]), a);
	if (t->fd != -1) {
		(void)fcntl(fd, F_SETFL, O_NONBLOCK);
		if (error == 0 && (flags & (WRITE_DSYNC | WRITE_SYNC)) != 0)
			error = result(fsync(fd));
	}
	if (close(fd) == -1 && error == 0)
		error = errno;
	return error;
}

/*
 * There is no such page of a mapping (SIGBUS), or it cannot be had, for want
 * of space for one (SIGSEGV).
 */
static void
on_fault(int sig, siginfo_t *si, void *ctx)
{
	struct worker *w = pthread_getspecific(self);

	if (w == NULL || !w->storing) {
		(void)signal(sig, SIG_DFL);
		return;
	}
	siglongjmp(w->fault, 1);
}

static int
store(struct worker *w, char *to, unsigned long seed, size_t len)
{

	if (sigsetjmp(w->fault, 1) != 0) {
		w->storing = false;
		return ENOSPC;
	}
	w->storing = true;
	pattern(to, seed, len);
	w->storing = false;
	return 0;
}

/* store file pos len seed: write by way of a mapping */
static int
file_store(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	const off_t pos = num(argv[0]);
	const off_t base = pos - pos % sysconf(_SC_PAGESIZE);
	const size_t len = num(argv[1]), all = pos - base + len;
	int error, fd;
	char *map;

	error = open_target(t, O_RDWR, &fd);
	if (error != 0)
		return error;
	map = mmap(NULL, all, PROT_READ | PROT_WRITE, MAP_SHARED, fd, base);
	if (map == MAP_FAILED) {
		error = errno;
	} else {
		error = store(w, map + (pos - base), num(argv[2]), len);
		(void)munmap(map, all);
	}
	(void)close(fd);
	return error;
}

/* read file pos len: the answer is the length and the CRC */
static int
file_read(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	const size_t len = num(argv[1]);
	char *data = must_alloc(len + 1);
	ssize_t done;
	int error, fd;

	error = open_target(t, O_RDONLY, &fd);
	if (error != 0) {
		free(data);
		return error;
	}
	done = pread(fd, data, len, num(argv[0]));
	if (done == -1)
		error = errno;
	else
		snprintf(a->str, sizeof(a->str), "%zd %08x", done,
		    crc(data, done));
	(void)close(fd);
	free(data);
	return error;
}

/* fallocate file mode pos len */
static int
file_fallocate(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	const int mode = num(argv[0]);
	int error, fd;

	if (mode != 0 && mode != MODE_PUNCH_KEEP)
		return ENOSYS;
	error = open_target(t, O_RDWR, &fd);
	if (error != 0)
		return error;
	if (mode == 0)
		error = posix_fallocate(fd, num(argv[1]), num(argv[2]));
	else
		error = result(fdiscard(fd, num(argv[1]), num(argv[2])));
	(void)close(fd);
	return error;
}

/* fsync file dataonly */
static int
file_fsync(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	int error, fd;

	error = open_target(t, O_RDWR, &fd);
	if (error != 0)
		return error;
	error = result(num(argv[0]) != 0 ? fdatasync(fd) : fsync(fd));
	(void)close(fd);
	return error;
}

/* close file: the last close after writing, unless it is held */
static int
file_close(struct worker *w, const struct target *t, char **argv,
    struct answer *a)
{
	int error, fd;

	error = open_target(t, O_RDWR, &fd);
	return error != 0 ? error : result(close(fd));
}

/*
 * Files open while their names go
 */
static int
do_drop(struct worker *w, char **argv, struct answer *a)
{
	int *p = held(w, argv[1]);
	const int fd = *p - 1;

	*p = 0;
	return fd == -1 ? EBADF : result(close(fd));
}

static int
do_hold(struct worker *w, char **argv, struct answer *a)
{
	struct target t;
	int error, fd;

	error = find(w, argv[2], &t);
	if (error != 0)
		return error;
	error = open_target(&t, O_RDWR, &fd);
	if (error == EISDIR)
		error = open_target(&t, O_RDONLY, &fd);
	if (error != 0)
		return error;
	if (*held(w, argv[1]) != 0)
		(void)do_drop(w, argv, a);
	*held(w, argv[1]) = fd + 1;
	return 0;
}

/*
 * The mount
 */

/*
 * sync(2) waits for nothing.  A change of the first directory that is made to
 * last takes with it all that is in the log before it.
 */
static int
do_sync(struct worker *w, char **argv, struct answer *a)
{
	int error, fd;

	sync();
	fd = open(top, O_RDONLY | O_DIRECTORY);
	if (fd == -1)
		return errno;
	error = result(futimens(fd, NULL));
	if (error == 0)
		error = result(fsync(fd));
	(void)close(fd);
	return error;
}

/* statfs: blocks, free blocks, files, free files */
static int
do_statfs(struct worker *w, char **argv, struct answer *a)
{
	struct statvfs st;

	if (statvfs(top, &st) == -1)
		return errno;
	snprintf(a->str, sizeof(a->str), "%ju %ju %ju %ju",
	    (uintmax_t)st.f_blocks, (uintmax_t)st.f_bfree,
	    (uintmax_t)st.f_files, (uintmax_t)st.f_ffree);
	return 0;
}

/* forget: have the kernel let go of vnodes, as far as it does */
static int
do_forget(struct worker *w, char **argv, struct answer *a)
{
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	int few = 300, was;
	size_t len = sizeof(was);

	pthread_mutex_lock(&lock);
	if (sysctlbyname("kern.maxvnodes", &was, &len, NULL, 0) == 0) {
		(void)sysctlbyname("kern.maxvnodes", NULL, NULL, &few,
		    sizeof(few));
		(void)sysctlbyname("kern.maxvnodes", NULL, NULL, &was,
		    sizeof(was));
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

static int
do_pager(struct worker *w, char **argv, struct answer *a)
{

	snprintf(a->str, sizeof(a->str), "0 0");
	return 0;
}

struct op {
	const char	*name;
	int		 argc;		/* with the name */
	int		(*fn)(struct worker *, char **, struct answer *);
	int		(*file)(struct worker *, const struct target *,
			    char **, struct answer *);
};

static const struct op ops[] = {
	{ "mknod",	5, do_mknod, NULL },
	{ "symlink",	3, do_symlink, NULL },
	{ "link",	3, do_link, NULL },
	{ "unlink",	2, do_unlink, NULL },
	{ "rmdir",	2, do_rmdir, NULL },
	{ "rename",	4, do_rename, NULL },
	{ "hold",	3, do_hold, NULL },
	{ "drop",	2, do_drop, NULL },
	{ "sync",	1, do_sync, NULL },
	{ "statfs",	1, do_statfs, NULL },
	{ "forget",	1, do_forget, NULL },
	{ "pager",	1, do_pager, NULL },
	{ "setattr",	4, NULL, file_setattr },
	{ "write",	7, NULL, file_write },
	{ "store",	5, NULL, file_store },
	{ "read",	4, NULL, file_read },
	{ "fallocate",	5, NULL, file_fallocate },
	{ "fsync",	3, NULL, file_fsync },
	{ "setxattr",	5, NULL, file_setxattr },
	{ "rmxattr",	3, NULL, file_rmxattr },
	{ "stat",	2, NULL, file_stat },
	{ "readdir",	2, NULL, file_readdir },
	{ "close",	2, NULL, file_close },
	{ NULL,		0, NULL, NULL }
};

static int
file_op(struct worker *w, const struct op *op, char **argv, struct answer *a)
{
	struct target t;
	int error;

	error = find(w, argv[1], &t);
	return error != 0 ? error : op->file(w, &t, argv + 2, a);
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

	pthread_mutex_lock(&w->lock);
	while (w->first == NULL && !w->stop)
		pthread_cond_wait(&w->cv, &w->lock);
	r = w->first;
	if (r != NULL) {
		w->first = r->next;
		if (w->first == NULL)
			w->lastp = &w->first;
	}
	pthread_mutex_unlock(&w->lock);
	return r;
}

static void *
worker_main(void *arg)
{
	struct worker *w = arg;
	struct request *r;
	struct answer a;
	unsigned int i;
	int error;

	pthread_setspecific(self, w);
	while ((r = worker_take(w)) != NULL) {
		memset(&a, 0, sizeof(a));
		error = perform(w, r, &a);
		printf("%u %d %s\n", r->thread, error, a.str);
		fflush(stdout);
		free(r);
	}
	for (i = 0; i < NHELD; i++)
		if (w->held[i] != 0)
			(void)close(w->held[i] - 1);
	return NULL;
}

static void
worker_start(struct worker *w)
{
	int error;

	pthread_mutex_init(&w->lock, NULL);
	pthread_cond_init(&w->cv, NULL);
	w->lastp = &w->first;
	w->started = true;
	error = pthread_create(&w->thread, NULL, worker_main, w);
	if (error != 0)
		errc(1, error, "pthread_create");
}

static void
worker_stop(struct worker *w)
{

	pthread_mutex_lock(&w->lock);
	w->stop = true;
	pthread_cond_signal(&w->cv);
	pthread_mutex_unlock(&w->lock);
	pthread_join(w->thread, NULL);
}

static struct request *
parse(const char *line)
{
	struct request *r = must_alloc(sizeof(*r) + strlen(line) + 1);
	char *s, *save = NULL;

	strcpy(r->line, line);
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
dispatch(struct request *r)
{
	struct worker *w = &workers[r->thread];

	if (!w->started)
		worker_start(w);
	pthread_mutex_lock(&w->lock);
	*w->lastp = r;
	w->lastp = &r->next;
	pthread_cond_signal(&w->cv);
	pthread_mutex_unlock(&w->lock);
}

static void
catch_faults(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = on_fault;
	sa.sa_flags = SA_SIGINFO;
	if (sigaction(SIGBUS, &sa, NULL) == -1 ||
	    sigaction(SIGSEGV, &sa, NULL) == -1)
		err(1, "sigaction");
}

int
main(int argc, char **argv)
{
	char *line = must_alloc(MAXLINE);
	struct request *r;
	unsigned int i;

	if (argc != 2) {
		fprintf(stderr, "usage: xfssh directory\n");
		return 2;
	}
	top = argv[1];
	(void)umask(0);
	pattern_init();
	if (pthread_key_create(&self, NULL) != 0)
		errx(1, "pthread_key_create");
	catch_faults();
	while (fgets(line, MAXLINE, stdin) != NULL) {
		r = parse(line);
		if (r == NULL)
			warnx("cannot understand: %.60s", line);
		else
			dispatch(r);
	}
	for (i = 0; i < NTHREADS; i++)
		if (workers[i].started)
			worker_stop(&workers[i]);
	free(line);
	return 0;
}
