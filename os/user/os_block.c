/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Disks.  Requests wait in one queue and several threads take them from it, so
 * they end in any order and several at a time, on a thread that is not the
 * one that made them.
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

struct os_bdev {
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

static int
flush(int fd)
{

	return fsync(fd) == 0 ? 0 : errno;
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
io_perform(const struct os_bdev *b, const struct os_io *io)
{
	int error;

	error = io_check(b, io);
	if (error == 0 && (io->flags & OS_IOF_PREFLUSH))
		error = flush(b->fd);
	if (error != 0)
		return error;
	switch (io->op) {
	case OS_IO_READ:
	case OS_IO_WRITE:
		error = transfer(b->fd, io->op == OS_IO_WRITE, io->data,
		    io->length, io->offset);
		break;
	case OS_IO_FLUSH:
		return flush(b->fd);
	case OS_IO_DISCARD:
		return 0;	/* the old contents are as good as any */
	default:
		return EOPNOTSUPP;
	}
	if (error == 0 && (io->flags & OS_IOF_FUA))
		error = flush(b->fd);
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

	os_user_may_sleep("os_bdev_submit");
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
