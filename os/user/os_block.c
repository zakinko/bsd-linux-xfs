/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Disks.  Requests wait in one queue and several threads take them from it, so
 * they end in any order and several at a time, on a thread that is not the
 * one that made them.
 *
 * To see what is left after a power failure, writes can be remembered until
 * they are flushed; see os_user_bdev_remember.
 */

#include <sys/stat.h>

#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#include "os.h"
#include "os_block.h"
#include "os_user.h"

#define IO_THREADS	4
#define MAX_SECTOR	65536U

/* A write that has not been flushed. */
struct record {
	struct record	*prev;
	struct record	*next;
	uint64_t	 offset;
	size_t		 length;
	bool		 durable;	/* it had OS_IOF_FUA */
	char		*data;		/* what was there, and then the new */
};

struct os_bdev {
	struct os_bdev	*next;		/* of all that are open */
	struct record	*rec_first;
	struct record	*rec_last;
	int		 fd;
	bool		 readonly;
	bool		 closing;
	unsigned int	 sector_size;
	uint64_t	 size;
	os_spin_t	 lock;
	os_cv_t		 cv;
	struct os_io	*first;		/* linked through os_private[0] */
	struct os_io	*last;
	unsigned int	 nthreads;
	os_thread_t	 threads[IO_THREADS];
	char		 name[64];
};

/*
 * All of it or an error.  A write that comes to nothing is one too.
 */
static int
transfer(int fd, bool write, char *data, uint64_t length, uint64_t offset)
{
	size_t len;
	ssize_t n;

	while (length > 0) {
		len = length < (1U << 30) ? (size_t)length : 1U << 30;
		n = write ? pwrite(fd, data, len, (off_t)offset) :
		    pread(fd, data, len, (off_t)offset);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			return errno;
		if (n == 0)
			return EIO;
		data += n;
		offset += (uint64_t)n;
		length -= (uint64_t)n;
	}
	return 0;
}

/*
 * The power failure.  While writes are remembered there is only one at a time
 * on all disks, so that they have an order.
 */
static pthread_mutex_t rec_lock = PTHREAD_MUTEX_INITIALIZER;
static struct os_bdev *bdevs;		/* under rec_lock */
static bool remember;
static unsigned long crash_after;	/* 0 if not at all */
static unsigned int crash_seed;

void
os_user_bdev_remember(void)
{

	remember = true;
}

void
os_user_crash_after(unsigned long writes, unsigned int seed)
{

	os_user_bdev_remember();
	crash_after = writes;
	crash_seed = seed;
}

static void
rec_drop(struct os_bdev *b)
{
	struct record *r;

	while ((r = b->rec_first) != NULL) {
		b->rec_first = r->next;
		free(r->data);
		free(r);
	}
	b->rec_last = NULL;
}

static void
rec_check(int error)
{

	if (error == 0)
		return;
	fprintf(stderr, "power failure: %s\n", strerror(error));
	_exit(4);
}

static void
rec_crash_bdev(struct os_bdev *b, unsigned int *seed)
{
	struct record *r;
	int keep;

	for (r = b->rec_last; r != NULL; r = r->prev)
		rec_check(transfer(b->fd, true, r->data, r->length,
		    r->offset));
	/* From nearly none to nearly all of them. */
	keep = rand_r(seed) % 5;
	for (r = b->rec_first; r != NULL; r = r->next)
		if (r->durable || rand_r(seed) % 4 < keep)
			rec_check(transfer(b->fd, true, r->data + r->length,
			    r->length, r->offset));
}

/* rec_lock is held, and stays so. */
static void __attribute__((__noreturn__))
rec_crash(unsigned int seed)
{
	struct os_bdev *b;

	for (b = bdevs; b != NULL; b = b->next)
		rec_crash_bdev(b, &seed);
	fprintf(stderr, "power failure\n");
	_exit(0);
}

void
os_user_crash(unsigned int seed)
{

	(void)pthread_mutex_lock(&rec_lock);
	rec_crash(seed);
}

static struct record *
rec_new(const struct os_io *io)
{
	struct record *r = calloc(1, sizeof(*r));

	if (r != NULL)
		r->data = malloc(io->length * 2);
	if (r == NULL || r->data == NULL)
		rec_check(ENOMEM);
	r->offset = io->offset;
	r->length = io->length;
	r->durable = (io->flags & OS_IOF_FUA) != 0;
	return r;
}

static int
rec_write(struct os_bdev *b, const struct os_io *io)
{
	struct record *r = rec_new(io);
	int error;

	(void)pthread_mutex_lock(&rec_lock);
	error = transfer(b->fd, false, r->data, r->length, r->offset);
	rec_check(error);
	memcpy(r->data + r->length, io->data, r->length);
	error = transfer(b->fd, true, r->data + r->length, r->length,
	    r->offset);
	r->prev = b->rec_last;
	if (b->rec_last != NULL)
		b->rec_last->next = r;
	else
		b->rec_first = r;
	b->rec_last = r;
	if (crash_after != 0 && --crash_after == 0)
		rec_crash(crash_seed);
	(void)pthread_mutex_unlock(&rec_lock);
	return error;
}

static int
flush(struct os_bdev *b)
{

	if (!remember)
		return fsync(b->fd) == 0 ? 0 : errno;
	(void)pthread_mutex_lock(&rec_lock);
	rec_drop(b);
	(void)pthread_mutex_unlock(&rec_lock);
	return 0;
}

static void
rec_open(struct os_bdev *b)
{

	(void)pthread_mutex_lock(&rec_lock);
	b->next = bdevs;
	bdevs = b;
	(void)pthread_mutex_unlock(&rec_lock);
}

static void
rec_close(struct os_bdev *b)
{
	struct os_bdev **p;

	(void)pthread_mutex_lock(&rec_lock);
	for (p = &bdevs; *p != NULL; p = &(*p)->next) {
		if (*p == b) {
			*p = b->next;
			break;
		}
	}
	rec_drop(b);
	(void)pthread_mutex_unlock(&rec_lock);
}

static int
io_check(const struct os_bdev *b, const struct os_io *io)
{

	if (io->op == OS_IO_FLUSH)
		return 0;
	if (io->op != OS_IO_READ && b->readonly)
		return EROFS;
	if (io->offset % b->sector_size != 0 ||
	    io->length % b->sector_size != 0)
		return EINVAL;
	if (io->offset > b->size || io->length > b->size - io->offset)
		return EIO;
	return 0;
}

static int
io_perform(struct os_bdev *b, const struct os_io *io)
{
	int error;

	error = io_check(b, io);
	if (error == 0 && (io->flags & OS_IOF_PREFLUSH))
		error = flush(b);
	if (error != 0)
		return error;
	switch (io->op) {
	case OS_IO_WRITE:
		if (remember)
			return rec_write(b, io);
		__attribute__((__fallthrough__));
	case OS_IO_READ:
		error = transfer(b->fd, io->op == OS_IO_WRITE, io->data,
		    io->length, io->offset);
		break;
	case OS_IO_FLUSH:
		return flush(b);
	case OS_IO_DISCARD:
		return 0;	/* the old contents are as good as any */
	default:
		return EOPNOTSUPP;
	}
	if (error == 0 && (io->flags & OS_IOF_FUA))
		error = flush(b);
	return error;
}

static struct os_io *
io_take(struct os_bdev *b)
{
	struct os_io *io = b->first;

	if (io != NULL) {
		b->first = io->os_private[0];
		if (b->first == NULL)
			b->last = NULL;
	}
	return io;
}

static void
io_main(void *arg)
{
	struct os_bdev *b = arg;
	struct os_io *io;
	int error;

	os_spin_enter(&b->lock);
	for (;;) {
		io = io_take(b);
		if (io == NULL && b->closing)
			break;
		if (io == NULL) {
			os_cv_wait(&b->cv, &b->lock);
			continue;
		}
		os_spin_exit(&b->lock);
		error = io_perform(b, io);
		os_user_set_completion(true);
		io->done(io, error);
		os_user_set_completion(false);
		os_spin_enter(&b->lock);
	}
	os_spin_exit(&b->lock);
}

void
os_bdev_submit(struct os_io *io)
{
	struct os_bdev *b = io->bdev;

	os_user_may_submit("os_bdev_submit");
	io->os_private[0] = NULL;
	os_spin_enter(&b->lock);
	if (b->last != NULL)
		b->last->os_private[0] = io;
	else
		b->first = io;
	b->last = io;
	os_cv_signal(&b->cv);
	os_spin_exit(&b->lock);
}

/*
 * Whatever kind of file it is, its end tells the size.
 */
static int
bdev_get_size(struct os_bdev *b)
{
	off_t end = lseek(b->fd, 0, SEEK_END);

	if (end < 0)
		return errno;
	b->size = (uint64_t)end - (uint64_t)end % b->sector_size;
	return 0;
}

static int
bdev_start(struct os_bdev *b)
{
	int error;

	for (; b->nthreads < IO_THREADS; b->nthreads++) {
		error = os_thread_create(&b->threads[b->nthreads], io_main, b,
		    "io");
		if (error != 0)
			return error;
	}
	return 0;
}

int
os_user_bdev_open(const char *path, bool readonly, unsigned int sector_size,
    struct os_bdev **bp)
{
	struct os_bdev *b;
	int error;

	if (sector_size < 512 || sector_size > MAX_SECTOR ||
	    (sector_size & (sector_size - 1)) != 0)
		return EINVAL;
	b = calloc(1, sizeof(*b));
	if (b == NULL)
		return ENOMEM;
	b->readonly = readonly;
	b->sector_size = sector_size;
	(void)snprintf(b->name, sizeof(b->name), "%s", path);
	os_spin_init(&b->lock, "bdev");
	os_cv_init(&b->cv, "bdev");
	b->fd = open(path, readonly ? O_RDONLY : O_RDWR);
	error = b->fd < 0 ? errno : bdev_get_size(b);
	if (error == 0)
		error = bdev_start(b);
	if (error != 0) {
		os_user_bdev_close(b);
		return error;
	}
	rec_open(b);
	*bp = b;
	return 0;
}

void
os_user_bdev_close(struct os_bdev *b)
{
	unsigned int i;

	os_spin_enter(&b->lock);
	b->closing = true;
	os_cv_broadcast(&b->cv);
	os_spin_exit(&b->lock);
	for (i = 0; i < b->nthreads; i++)
		os_thread_join(&b->threads[i]);
	rec_close(b);
	if (b->fd >= 0)
		(void)close(b->fd);
	os_cv_destroy(&b->cv);
	os_spin_destroy(&b->lock);
	free(b);
}

uint64_t
os_bdev_size(struct os_bdev *b)
{

	return b->size;
}

unsigned int
os_bdev_sector_size(struct os_bdev *b)
{

	return b->sector_size;
}

unsigned int
os_bdev_phys_sector_size(struct os_bdev *b)
{

	return b->sector_size;
}

bool
os_bdev_readonly(struct os_bdev *b)
{

	return b->readonly;
}

bool
os_bdev_has_write_cache(struct os_bdev *b)
{

	(void)b;
	return true;		/* the page cache */
}

bool
os_bdev_can_discard(struct os_bdev *b)
{

	return !b->readonly;
}

const char *
os_bdev_name(struct os_bdev *b)
{

	return b->name;
}
