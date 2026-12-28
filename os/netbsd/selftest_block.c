/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Try out port/os_block.h on a device whose contents nobody wants.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"
#include "selftest.h"

#include <sys/atomic.h>

struct st_wait {
	os_spin_t	 lock;
	os_cv_t		 cv;
	unsigned int	 out;
	unsigned int	 answers;
};

struct st_req {
	struct os_io	 io;
	int		 error;
};

static void
st_done(struct os_io *io, int error)
{
	struct st_req *r = container_of(io, struct st_req, io);
	struct st_wait *w = io->arg;

	os_spin_enter(&w->lock);
	r->error = error;
	w->out--;
	w->answers++;
	os_cv_broadcast(&w->cv);
	os_spin_exit(&w->lock);
}

static void
st_submit(struct st_wait *w, struct st_req *r, struct os_bdev *b, int op,
    unsigned int flags, uint64_t offset, uint64_t length, void *data)
{

	r->error = -1;
	r->io = (struct os_io) {
		.bdev = b,
		.op = op,
		.flags = flags,
		.offset = offset,
		.length = length,
		.data = data,
		.done = st_done,
		.arg = w,
	};
	os_spin_enter(&w->lock);
	w->out++;
	os_spin_exit(&w->lock);
	os_bdev_submit(&r->io);
}

static void
st_drain(struct st_wait *w)
{

	os_spin_enter(&w->lock);
	while (w->out != 0)
		os_cv_wait(&w->cv, &w->lock);
	os_spin_exit(&w->lock);
}

static int
st_io(struct st_wait *w, struct os_bdev *b, int op, unsigned int flags,
    uint64_t offset, uint64_t length, void *data)
{
	struct st_req r;

	st_submit(w, &r, b, op, flags, offset, length, data);
	st_drain(w);
	return r.error;
}

/* Every sector is different, and says where it belongs. */
static void
st_fill(uint32_t *p, uint64_t offset, size_t len, uint32_t seed)
{
	size_t i;

	for (i = 0; i < len / sizeof(*p); i++)
		p[i] = seed ^ (uint32_t)(offset / sizeof(*p) + i) * 2654435761U;
}

static bool
st_verify(const uint32_t *p, uint64_t offset, size_t len, uint32_t seed)
{
	size_t i;

	for (i = 0; i < len / sizeof(*p); i++) {
		if (p[i] !=
		    (seed ^ (uint32_t)(offset / sizeof(*p) + i) * 2654435761U))
			return false;
	}
	return true;
}

#define ST_BIG		((size_t)4 * 1024 * 1024 + 3 * PAGE_SIZE)

/* One request far beyond MAXPHYS, read back whole and in small pieces. */
static void
st_big(struct st_wait *w, struct os_bdev *b, void *buf, unsigned int flags,
    uint64_t offset, uint32_t seed)
{
	const unsigned int sec = os_bdev_sector_size(b);
	uint64_t at;
	size_t len;

	st_fill(buf, offset, ST_BIG, seed);
	ST_CHECK(st_io(w, b, OS_IO_WRITE, flags, offset, ST_BIG, buf) == 0);

	memset(buf, 0, ST_BIG);
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, offset, ST_BIG, buf) == 0);
	ST_CHECK(st_verify(buf, offset, ST_BIG, seed));

	for (at = 0; at + 17 * sec <= ST_BIG; at += 311 * sec) {
		len = 17 * sec;
		memset(buf, 0, len);
		ST_CHECK(st_io(w, b, OS_IO_READ, OS_IOF_META, offset + at, len,
		    buf) == 0);
		ST_CHECK(st_verify(buf, offset + at, len, seed));
	}
}

#define ST_MANY		64

/* Many at once, with flushes in between, all answered exactly once. */
static void
st_many(struct st_wait *w, struct os_bdev *b, uint8_t *buf)
{
	const size_t each = ST_BIG / ST_MANY / PAGE_SIZE * PAGE_SIZE;
	struct st_req *r, *f;
	unsigned int i;

	r = os_alloc(sizeof(*r) * ST_MANY * 2, 0);
	f = r + ST_MANY;
	w->answers = 0;
	st_fill((uint32_t *)buf, 0, each * ST_MANY, 7);
	for (i = 0; i < ST_MANY; i++) {
		st_submit(w, &r[i], b, OS_IO_WRITE,
		    (i & 1 ? OS_IOF_FUA : 0) | (i & 2 ? OS_IOF_PREFLUSH : 0),
		    i * each, each, buf + i * each);
		st_submit(w, &f[i], b, OS_IO_FLUSH, 0, 0, 0, NULL);
	}
	st_drain(w);
	ST_CHECK(w->answers == ST_MANY * 2);
	for (i = 0; i < ST_MANY * 2; i++)
		ST_CHECK(r[i].error == 0);
	os_free(r, sizeof(*r) * ST_MANY * 2);

	memset(buf, 0, each * ST_MANY);
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, 0, each * ST_MANY, buf) == 0);
	ST_CHECK(st_verify((uint32_t *)buf, 0, each * ST_MANY, 7));
}

static void
st_refused(struct st_wait *w, struct os_bdev *b, void *buf)
{
	const uint64_t size = os_bdev_size(b);
	const unsigned int sec = os_bdev_sector_size(b);

	ST_CHECK(st_io(w, b, OS_IO_READ, 0, size, sec, buf) == EIO);
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, size - sec, 2 * sec, buf) == EIO);
	ST_CHECK(st_io(w, b, OS_IO_WRITE, 0, -(uint64_t)sec, 2 * sec, buf)
	    == EIO);
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, sec / 2, sec, buf) == EINVAL);
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, 0, sec / 2, buf) == EINVAL);
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, size - sec, sec, buf) == 0);
	ST_CHECK(st_io(w, b, OS_IO_WRITE, OS_IOF_PREFLUSH, 0, 0, NULL) == 0);
}

/* The neighbours of a discarded range must not change. */
static void
st_discard(struct st_wait *w, struct os_bdev *b, void *buf)
{
	const uint64_t at = 8 * 1024 * 1024, len = 1024 * 1024;
	int error;

	st_fill(buf, at - len, 3 * len, 9);
	ST_CHECK(st_io(w, b, OS_IO_WRITE, 0, at - len, 3 * len, buf) == 0);
	error = st_io(w, b, OS_IO_DISCARD, 0, at, len, NULL);
	printf("xfs selftest: discard: error %d\n", error);
	ST_CHECK(error == 0 || !os_bdev_can_discard(b));

	ST_CHECK(st_io(w, b, OS_IO_READ, 0, at - len, len, buf) == 0);
	ST_CHECK(st_verify(buf, at - len, len, 9));
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, at + len, len, buf) == 0);
	ST_CHECK(st_verify(buf, at + len, len, 9));
}

static void
st_readonly(struct st_wait *w, const char *device, void *buf)
{
	struct os_bdev *b;
	int error;

	error = os_bdev_open(device, true, &b);
	ST_CHECK(error == 0);
	if (error)
		return;
	ST_CHECK(os_bdev_readonly(b));
	ST_CHECK(st_io(w, b, OS_IO_WRITE, 0, 0, PAGE_SIZE, buf) == EROFS);
	ST_CHECK(st_io(w, b, OS_IO_READ, 0, 0, PAGE_SIZE, buf) == 0);
	os_bdev_close(b);
}

void
nb_st_block(const char *device)
{
	struct st_wait w = { .out = 0 };
	struct os_bdev *b;
	void *buf;
	int error;

	ST_CHECK(os_bdev_open("/nonexistent", false, &b) == ENOENT);
	ST_CHECK(os_bdev_open("/dev/null", false, &b) == ENOTBLK);
	error = os_bdev_open(device, false, &b);
	ST_CHECK(error == 0);
	if (error)
		return;
	printf("xfs selftest: %s: %ju bytes, sector %u/%u, cache %d, "
	    "discard %d\n", os_bdev_name(b), (uintmax_t)os_bdev_size(b),
	    os_bdev_sector_size(b), os_bdev_phys_sector_size(b),
	    os_bdev_has_write_cache(b), os_bdev_can_discard(b));

	os_spin_init(&w.lock, "stio");
	os_cv_init(&w.cv, "stio");
	buf = os_alloc(ST_BIG, 0);

	st_big(&w, b, buf, 0, 0, 1);
	st_big(&w, b, buf, OS_IOF_FUA, 1024 * 1024, 2);
	st_big(&w, b, buf, OS_IOF_PREFLUSH, PAGE_SIZE, 3);
	st_big(&w, b, buf, OS_IOF_PREFLUSH | OS_IOF_FUA | OS_IOF_META, 0, 4);
	st_many(&w, b, buf);
	st_refused(&w, b, buf);
	st_discard(&w, b, buf);
	os_bdev_close(b);
	st_readonly(&w, device, buf);

	os_free(buf, ST_BIG);
	os_cv_destroy(&w.cv);
	os_spin_destroy(&w.lock);
}
