/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <stdlib.h>
#include <unistd.h>

#include "sync_test.h"
#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/container_of.h>
#include <linux/semaphore.h>
#include <linux/vmalloc.h>
#include <linux/workqueue.h>

/*
 * Buffers as XFS has them: locked by the thread that starts the I/O, and
 * unlocked where the I/O ends or in a work queued from there.
 */
#define NBUFS		32
#define BUF_BYTES	8192

struct buf {
	struct os_io		io;
	struct work_struct	work;
	struct semaphore	sema;
	struct completion	done;
	unsigned char		*data;
	int			error;
	bool			async;
};

static struct buf bufs[NBUFS];
static struct workqueue_struct *io_wkq;
static struct os_bdev *disk;
static pthread_t submitter;

static void
buf_work(struct work_struct *w)
{
	struct buf *b = container_of(w, struct buf, work);

	up(&b->sema);
}

static void
buf_done(struct os_io *io, int error)
{
	struct buf *b = io->arg;

	CHECK(!pthread_equal(pthread_self(), submitter));
	b->error = error;
	if (b->async)
		CHECK(queue_work(io_wkq, &b->work));
	else
		complete(&b->done);
}

static void
buf_submit(struct buf *b, int op, unsigned int flags, uint64_t offset,
    uint64_t length)
{

	b->io.bdev = disk;
	b->io.op = op;
	b->io.flags = flags;
	b->io.offset = offset;
	b->io.length = length;
	b->io.data = b->data;
	b->io.done = buf_done;
	b->io.arg = b;
	os_bdev_submit(&b->io);
}

static int
buf_wait(struct buf *b, int op, unsigned int flags, uint64_t offset,
    uint64_t length)
{

	b->async = false;
	buf_submit(b, op, flags, offset, length);
	wait_for_completion(&b->done);
	return b->error;
}

static void
make_file(char *path)
{
	int fd = mkstemp(path);

	CHECK(fd >= 0);
	CHECK(ftruncate(fd, NBUFS * BUF_BYTES) == 0);
	CHECK(close(fd) == 0);
}

static void
errors_check(void)
{
	struct buf *b = &bufs[0];
	uint64_t end = NBUFS * BUF_BYTES;

	down(&b->sema);
	CHECK(buf_wait(b, OS_IO_READ, 0, end, 512) == EIO);
	CHECK(buf_wait(b, OS_IO_READ, 0, end - 512, 1024) == EIO);
	CHECK(buf_wait(b, OS_IO_READ, 0, 512, UINT64_MAX - 511) == EIO);
	CHECK(buf_wait(b, OS_IO_READ, 0, 100, 512) == EINVAL);
	CHECK(buf_wait(b, OS_IO_FLUSH, 0, 0, 0) == 0);
	CHECK(buf_wait(b, OS_IO_DISCARD, 0, 0, 512) == 0);
	CHECK(buf_wait(b, 99, 0, 0, 512) == EOPNOTSUPP);
	up(&b->sema);
}

static void
rounds_check(void)
{
	unsigned int round, i;
	struct buf *b;

	for (round = 1; round <= 50; round++) {
		for (i = 0; i < NBUFS; i++) {
			b = &bufs[i];
			down(&b->sema);
			memset(b->data, (int)(round + i), BUF_BYTES);
			b->async = true;
			buf_submit(b, OS_IO_WRITE, i == 0 ?
			    OS_IOF_PREFLUSH | OS_IOF_FUA : 0,
			    (uint64_t)i * BUF_BYTES, BUF_BYTES);
		}
		for (i = 0; i < NBUFS; i++) {
			b = &bufs[i];
			down(&b->sema);
			CHECK(b->error == 0);
			memset(b->data, 0, BUF_BYTES);
			CHECK(buf_wait(b, OS_IO_READ, 0,
			    (uint64_t)i * BUF_BYTES, BUF_BYTES) == 0);
			CHECK(b->data[0] == (unsigned char)(round + i));
			CHECK(b->data[BUF_BYTES - 1] ==
			    (unsigned char)(round + i));
			up(&b->sema);
		}
	}
}

void
test_block(void)
{
	char path[] = "sync_test.XXXXXX";
	unsigned int i;

	make_file(path);
	submitter = pthread_self();
	io_wkq = alloc_workqueue("io", WQ_MEM_RECLAIM, 0);
	CHECK(io_wkq != NULL);
	for (i = 0; i < NBUFS; i++) {
		sema_init(&bufs[i].sema, 1);
		init_completion(&bufs[i].done);
		INIT_WORK(&bufs[i].work, buf_work);
		bufs[i].data = vmalloc(BUF_BYTES);
		CHECK(bufs[i].data != NULL);
	}
	CHECK(os_user_bdev_open(path, false, 100, &disk) == EINVAL);
	CHECK(os_user_bdev_open("no/such/file", false, 512, &disk) == ENOENT);
	CHECK(os_user_bdev_open(path, false, 512, &disk) == 0);
	CHECK(os_bdev_size(disk) == NBUFS * BUF_BYTES);
	errors_check();
	rounds_check();
	flush_workqueue(io_wkq);
	os_user_bdev_close(disk);

	CHECK(os_user_bdev_open(path, true, 4096, &disk) == 0);
	CHECK(os_bdev_readonly(disk) && !os_bdev_can_discard(disk));
	CHECK(buf_wait(&bufs[0], OS_IO_WRITE, 0, 0, 4096) == EROFS);
	os_user_bdev_close(disk);
	for (i = 0; i < NBUFS; i++)
		vfree(bufs[i].data);
	destroy_workqueue(io_wkq);
	CHECK(unlink(path) == 0);
}
