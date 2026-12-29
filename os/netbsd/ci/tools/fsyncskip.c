/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 *
 * Does fsync(2) leave out a page that is dirty while somebody else reads
 * another page of the same block?
 *
 * usage: fsyncskip [-c] file raw-device rounds
 *
 * The file is made on a file system whose blocks are larger than a page.  In
 * each round its first page is changed by way of mmap(2), for write(2) makes the
 * whole block dirty.  The later pages are thrown out of memory, and while a
 * thread has one of these read in, by a page fault, the file is synced.  Then
 * the first page is read from the raw device.  With -c nobody reads, for
 * comparison.
 */

#include <sys/mman.h>

#include <err.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define PAGES	8
#define OTHER	4	/* the one to read */
#define SCAN	(1 << 20)

struct stamp {
	char		magic[16];
	uint64_t	nonce;
	uint32_t	page;
	uint32_t	round;
};

static size_t pgsz;
static unsigned char *map;
static pthread_barrier_t begin, end;

static long long fault_from, fault_to;	/* in the round */

static long long
now(void)
{
	struct timespec ts;

	(void)clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void *
reader(void *arg)
{
	unsigned int i, rounds = *(unsigned int *)arg;

	for (i = 0; i < rounds; i++) {
		(void)pthread_barrier_wait(&begin);
		fault_from = now();
		(void)*(volatile unsigned char *)(map + OTHER * pgsz);
		fault_to = now();
		(void)pthread_barrier_wait(&end);
	}
	return NULL;
}

static void
put(int fd, struct stamp *st, uint32_t page, uint32_t round)
{

	st->page = page;
	st->round = round;
	if (pwrite(fd, st, pgsz, (off_t)(page * pgsz)) != (ssize_t)pgsz)
		err(1, "pwrite");
}

/* Where the first page is on the device. */
static off_t
find(int raw, const struct stamp *want)
{
	char *buf = malloc(SCAN);
	struct stamp st;
	off_t off;
	ssize_t i, n;

	if (buf == NULL)
		err(1, "malloc");
	for (off = 0; (n = pread(raw, buf, SCAN, off)) > 0; off += n) {
		for (i = 0; i + (ssize_t)sizeof(st) <= n; i += 512) {
			memcpy(&st, buf + i, sizeof(st));
			if (memcmp(&st, want, sizeof(st)) == 0) {
				free(buf);
				return off + i;
			}
		}
	}
	errx(1, "the file is not on the device");
}

static uint32_t
on_disk(int raw, off_t where, char *buf)
{
	struct stamp st;

	if (pread(raw, buf, pgsz, where) != (ssize_t)pgsz)
		err(1, "raw pread");
	memcpy(&st, buf, sizeof(st));
	return st.round;
}

static void
spin(long long ns)
{
	const long long until = now() + ns;

	while (now() < until)
		continue;
}

int
main(int argc, char **argv)
{
	unsigned int i, rounds, left_out = 0, still = 0;
	unsigned int resident = 0, during = 0, early = 0;
	long long sync_from, faults = 0;
	char core;
	int fd, raw, alone = 0;
	pthread_t t;
	struct stamp *st;
	char *buf;
	off_t where;

	if (argc == 5 && strcmp(argv[1], "-c") == 0) {
		alone = 1;
		argv++;
		argc--;
	}
	if (argc != 4)
		errx(1, "usage: fsyncskip [-c] file raw-device rounds");
	rounds = (unsigned int)atoi(argv[3]);
	pgsz = (size_t)sysconf(_SC_PAGESIZE);
	st = calloc(1, pgsz);
	buf = malloc(pgsz);
	if (st == NULL || buf == NULL)
		err(1, "malloc");
	strcpy(st->magic, "fsyncskip");
	st->nonce = (uint64_t)time(NULL) << 20 ^ (uint64_t)getpid();

	if ((fd = open(argv[1], O_RDWR | O_CREAT | O_TRUNC, 0600)) == -1)
		err(1, "%s", argv[1]);
	if ((raw = open(argv[2], O_RDONLY)) == -1)
		err(1, "%s", argv[2]);
	for (i = PAGES; i-- > 0;)
		put(fd, st, i, 0);
	if (fsync(fd) == -1)
		err(1, "fsync");
	where = find(raw, st);
	map = mmap(NULL, PAGES * pgsz, PROT_READ | PROT_WRITE,
	    MAP_SHARED, fd, 0);
	if (map == MAP_FAILED)
		err(1, "mmap");
	(void)madvise(map, PAGES * pgsz, MADV_RANDOM);

	(void)pthread_barrier_init(&begin, NULL, 2);
	(void)pthread_barrier_init(&end, NULL, 2);
	if (!alone && pthread_create(&t, NULL, reader, &rounds) != 0)
		errx(1, "pthread_create");
	for (i = 1; i <= rounds; i++) {
		st->round = i;
		memcpy(map, st, sizeof(*st));
		if (msync(map + OTHER * pgsz, (PAGES - OTHER) * pgsz,
		    MS_INVALIDATE) == -1)
			err(1, "msync");
		if (mincore(map + OTHER * pgsz, pgsz, &core) == 0 &&
		    (core & 1) != 0)
			resident++;
		if (on_disk(raw, where, buf) == i)
			early++;
		if (!alone)
			(void)pthread_barrier_wait(&begin);
		spin(i % 200 * 2000LL);
		sync_from = now();
		if (fsync(fd) == -1)
			err(1, "fsync");
		if (on_disk(raw, where, buf) != i)
			left_out++;
		if (!alone) {
			(void)pthread_barrier_wait(&end);
			faults += fault_to - fault_from;
			during += fault_from < sync_from &&
			    sync_from < fault_to;
		}
		if (fsync(fd) == -1)
			err(1, "fsync");
		if (on_disk(raw, where, buf) != i)
			still++;
	}
	printf("written before the fsync in %u\n", early);
	if (!alone)
		printf("the page to read was in memory in %u, was read in "
		    "%lld us, fsync began meanwhile in %u\n", resident,
		    faults / rounds / 1000, during);
	printf("%s: %u rounds, fsync left out the page in %u, "
	    "one more fsync in %u\n", alone ? "alone" : "with a reader",
	    rounds, left_out, still);
	return 0;
}
