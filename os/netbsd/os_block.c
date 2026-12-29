/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Block I/O to a device vnode.
 *
 * A request becomes as many struct bufs as the driver needs.  They are not
 * nested bufs: nestiobuf(9) counts in an int, and a request here may be
 * longer than that.
 *
 * NetBSD has no request that empties a write cache; there is an ioctl, which
 * sleeps.  A thread per device makes it on behalf of the requests, and one
 * ioctl serves all that were waiting when it started.
 *
 * Completion.  biodone() calls b_iodone in a SOFTINT_BIO soft interrupt when
 * the driver reported from a hardware interrupt, and in the driver's own
 * thread otherwise.  Requests that had to be flushed are answered from the
 * thread here.  So done() runs in any of the three.
 */

#include <sys/cdefs.h>

#include "nb_impl.h"

#include <sys/atomic.h>
#include <sys/buf.h>
#include <sys/conf.h>
#include <sys/disk.h>
#include <sys/dkio.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/kmem.h>
#include <sys/namei.h>
#include <sys/vnode.h>

#include <miscfs/specfs/specdev.h>

/* What os_io.os_private holds. */
struct nb_iostate {
	struct os_io		 *next;		/* on a worker's queue */
	volatile unsigned int	  pending;	/* bufs out, and one */
	volatile unsigned int	  error;	/* the first one */
	void			(*step)(struct os_io *, int);
};
CTASSERT(sizeof(struct nb_iostate) <= sizeof(((struct os_io *)0)->os_private));

/* A thread with a queue of requests, taken all at once. */
struct nb_worker {
	kmutex_t	  lock;
	kcondvar_t	  work;
	struct os_io	 *head;
	struct os_io	**tail;
	bool		  dying;
	struct os_bdev	 *bdev;
	void		(*fn)(struct os_bdev *, struct os_io *);
	os_thread_t	  thread;
};

/*
 * Bufs for when there is no memory for one.  Memory gets free by writing, so
 * who writes may not wait for memory.  These come back when what they are used
 * for is written.
 */
#define NB_RESERVE	16

struct nb_reserve {
	kmutex_t	  lock;
	kcondvar_t	  back;
	unsigned int	  count;
	struct buf	 *bufs[NB_RESERVE];
};

struct os_bdev {
	struct vnode	 *vp;
	uint64_t	  size;
	unsigned int	  secsize;
	unsigned int	  physsecsize;
	unsigned int	  maxphys;
	int		  cache;	/* DKCACHE_* */
	bool		  readonly;
	bool		  candiscard;
	struct nb_worker  flusher;
	struct nb_worker  discarder;
	struct nb_worker  pageout;
	struct nb_reserve reserve;
	char		  name[sizeof(((struct dkwedge_info *)0)->dkw_devname)];
};

/* Discard this much at a time.  Drivers keep the length in an int. */
#define NB_DISCARD_MAX	((uint64_t)1 << 30)

static inline struct nb_iostate *
nb_state(struct os_io *io)
{

	return (struct nb_iostate *)io->os_private;
}

/*
 * Workers.
 */

static void
nb_worker_queue(struct nb_worker *w, struct os_io *io)
{

	nb_state(io)->next = NULL;
	mutex_spin_enter(&w->lock);
	*w->tail = io;
	w->tail = &nb_state(io)->next;
	cv_signal(&w->work);
	mutex_spin_exit(&w->lock);
}

static void
nb_worker_main(void *arg)
{
	struct nb_worker *w = arg;
	struct os_io *batch;

	mutex_spin_enter(&w->lock);
	for (;;) {
		if (w->head == NULL) {
			if (w->dying)
				break;
			cv_wait(&w->work, &w->lock);
			continue;
		}
		batch = w->head;
		w->head = NULL;
		w->tail = &w->head;
		mutex_spin_exit(&w->lock);
		(*w->fn)(w->bdev, batch);
		mutex_spin_enter(&w->lock);
	}
	mutex_spin_exit(&w->lock);
}

static int
nb_worker_start(struct nb_worker *w, struct os_bdev *b, const char *name,
    void (*fn)(struct os_bdev *, struct os_io *))
{
	int error;

	mutex_init(&w->lock, MUTEX_DEFAULT, IPL_VM);
	cv_init(&w->work, name);
	w->head = NULL;
	w->tail = &w->head;
	w->dying = false;
	w->bdev = b;
	w->fn = fn;
	error = os_thread_create(&w->thread, nb_worker_main, w, name);
	if (error) {
		cv_destroy(&w->work);
		mutex_destroy(&w->lock);
	}
	return error;
}

static void
nb_worker_stop(struct nb_worker *w)
{

	mutex_spin_enter(&w->lock);
	w->dying = true;
	cv_signal(&w->work);
	mutex_spin_exit(&w->lock);
	os_thread_join(&w->thread);
	cv_destroy(&w->work);
	mutex_destroy(&w->lock);
}

/*
 * The reserve of bufs.
 */

static void
nb_reserve_init(struct nb_reserve *r)
{

	mutex_init(&r->lock, MUTEX_DEFAULT, IPL_VM);
	cv_init(&r->back, "xfsbuf");
	for (r->count = 0; r->count < NB_RESERVE; r->count++)
		r->bufs[r->count] = getiobuf(NULL, true);
}

static void
nb_reserve_destroy(struct nb_reserve *r)
{

	KASSERT(r->count == NB_RESERVE);
	while (r->count != 0)
		putiobuf(r->bufs[--r->count]);
	cv_destroy(&r->back);
	mutex_destroy(&r->lock);
}

static struct buf *
nb_reserve_take(struct nb_reserve *r)
{
	struct buf *bp;

	mutex_spin_enter(&r->lock);
	while (r->count == 0)
		cv_wait(&r->back, &r->lock);
	bp = r->bufs[--r->count];
	mutex_spin_exit(&r->lock);
	return bp;
}

/* False if it is full. */
static bool
nb_reserve_put(struct nb_reserve *r, struct buf *bp)
{
	bool room;

	mutex_spin_enter(&r->lock);
	room = r->count < NB_RESERVE;
	if (room) {
		r->bufs[r->count++] = bp;
		cv_signal(&r->back);
	}
	mutex_spin_exit(&r->lock);
	return room;
}

/* So that the reserve is used in tests without a shortage, too. */
static bool
nb_buf_pretend(void)
{
#ifdef XPORT_DEBUG
	static volatile unsigned int n;

	return atomic_inc_uint_nv(&n) % 16 == 0;
#else
	return false;
#endif
}

static struct buf *
nb_buf_get(struct os_bdev *b)
{
	struct buf *bp;

	bp = nb_buf_pretend() ? NULL : getiobuf(b->vp, false);
	if (bp == NULL) {
		bp = nb_reserve_take(&b->reserve);
		bp->b_vp = b->vp;
		bp->b_objlock = b->vp->v_interlock;
	}
	return bp;
}

/* It does not matter where it is from, but it has to be like a new one. */
static void
nb_buf_put(struct os_bdev *b, struct buf *bp)
{

	buf_destroy(bp);
	buf_init(bp);
	bp->b_vp = NULL;
	if (!nb_reserve_put(&b->reserve, bp))
		putiobuf(bp);
}

/*
 * Reads and writes.
 */

static bool
nb_dev_has_fua(struct os_bdev *b)
{

	return (b->cache & DKCACHE_FUA) != 0;
}

static void
nb_io_finish(struct os_io *io, int error)
{

	(*io->done)(io, error);
}

/* The transfer is over, but FUA asks for more than that. */
static void
nb_io_transferred(struct os_io *io, int error)
{
	struct os_bdev *b = io->bdev;

	if (error == 0 && io->op == OS_IO_WRITE &&
	    (io->flags & OS_IOF_FUA) != 0 &&
	    !nb_dev_has_fua(b) && os_bdev_has_write_cache(b)) {
		nb_state(io)->step = nb_io_finish;
		nb_worker_queue(&b->flusher, io);
		return;
	}
	nb_io_finish(io, error);
}

static void
nb_io_release(struct os_io *io)
{
	struct nb_iostate *st = nb_state(io);

	membar_release();
	if (atomic_dec_uint_nv(&st->pending) != 0)
		return;
	membar_acquire();
	nb_io_transferred(io, (int)st->error);
}

static void
nb_buf_done(struct buf *bp)
{
	struct os_io *io = bp->b_private;
	int error = bp->b_error;

	if (error == 0 && bp->b_resid != 0)
		error = EIO;
	nb_buf_put(io->bdev, bp);
	if (error != 0)
		(void)atomic_cas_uint(&nb_state(io)->error, 0,
		    (unsigned int)error);
	nb_io_release(io);
}

static int
nb_buf_flags(struct os_io *io)
{
	int flags;

	if (io->op == OS_IO_READ)
		return B_READ | B_ASYNC;
	flags = B_WRITE | B_ASYNC;
	if ((io->flags & OS_IOF_FUA) != 0 && nb_dev_has_fua(io->bdev))
		flags |= B_MEDIA_FUA;
	return flags;
}

static void
nb_buf_start(struct os_io *io, uint64_t skip, unsigned int len)
{
	struct vnode *vp = io->bdev->vp;
	struct buf *bp;

	bp = nb_buf_get(io->bdev);
	bp->b_flags = nb_buf_flags(io);
	bp->b_cflags = BC_BUSY | BC_NOCACHE;
	bp->b_data = (char *)io->data + skip;
	bp->b_blkno = btodb(io->offset + skip);
	bp->b_bcount = bp->b_bufsize = bp->b_resid = len;
	bp->b_iodone = nb_buf_done;
	bp->b_private = io;
	if (io->flags & OS_IOF_META)
		BIO_SETPRIO(bp, BPRIO_TIMECRITICAL);

	if (io->op == OS_IO_WRITE) {
		mutex_enter(vp->v_interlock);
		vp->v_numoutput++;
		mutex_exit(vp->v_interlock);
	}
	(void)VOP_STRATEGY(vp, bp);
}

/* The count starts at one, so that it cannot get to zero in the loop. */
static void
nb_io_transfer(struct os_io *io, int error)
{
	struct nb_iostate *st = nb_state(io);
	const unsigned int maxphys = io->bdev->maxphys;
	const uint64_t length = io->length;
	uint64_t skip;
	unsigned int len;

	if (error != 0 || length == 0) {
		nb_io_finish(io, error);
		return;
	}

	st->error = 0;
	st->pending = 1;
	for (skip = 0; skip < length; skip += len) {
		len = (unsigned int)MIN(length - skip, maxphys);
		atomic_inc_uint(&st->pending);
		nb_buf_start(io, skip, len);
	}
	nb_io_release(io);
}

/*
 * What the page daemon writes.  Below spec_strategy(), a snapshot of fss(4) may
 * have to save the old blocks first.  That sleeps, so the page daemon gets
 * ENOMEM instead, and the pages would be lost with that error.
 */
static void
nb_pageout_batch(struct os_bdev *b, struct os_io *io)
{
	struct os_io *next;

	for (; io != NULL; io = next) {
		next = nb_state(io)->next;
		nb_io_transfer(io, 0);
	}
}

/*
 * Flushing.
 */

/*
 * A device without the ioctl has no cache that we could empty.  It is also
 * what drivers for devices without a cache say, so it is not an error.
 */
static int
nb_cache_sync(struct os_bdev *b)
{
	int force = 0, error;

	if (!os_bdev_has_write_cache(b))
		return 0;
	error = VOP_IOCTL(b->vp, DIOCCACHESYNC, &force, FWRITE, FSCRED);
	if (error == ENOTTY || error == EOPNOTSUPP || error == ENODEV) {
		printf("xfs: %s: cannot flush the write cache (error %d)\n",
		    b->name, error);
		b->cache &= ~DKCACHE_WRITE;
		error = 0;
	}
	return error;
}

/* Whoever is in the batch was finished writing before the ioctl began. */
static void
nb_flush_batch(struct os_bdev *b, struct os_io *io)
{
	struct os_io *next;
	int error;

	error = nb_cache_sync(b);
	for (; io != NULL; io = next) {
		next = nb_state(io)->next;
		(*nb_state(io)->step)(io, error);
	}
}

/*
 * Discarding.
 */

static int
nb_discard(struct os_bdev *b, uint64_t offset, uint64_t length)
{
	uint64_t n;
	int error = 0;

	vn_lock(b->vp, LK_EXCLUSIVE | LK_RETRY);
	for (; error == 0 && length != 0; offset += n, length -= n) {
		n = MIN(length, NB_DISCARD_MAX);
		error = VOP_FDISCARD(b->vp, offset, n);
	}
	VOP_UNLOCK(b->vp);

	if (error == ENODEV)
		error = EOPNOTSUPP;
	if (error == EOPNOTSUPP)
		b->candiscard = false;
	return error;
}

static void
nb_discard_batch(struct os_bdev *b, struct os_io *io)
{
	struct os_io *next;

	for (; io != NULL; io = next) {
		next = nb_state(io)->next;
		nb_io_finish(io, nb_discard(b, io->offset, io->length));
	}
}

/*
 * dk_discard() in dev/dksubr.c hands dk_translate() a block number in units
 * of the sector size where that expects DEV_BSIZE, so on a disk with larger
 * sectors the wrong place would be erased.  Do not ask such a disk.
 */
static bool
nb_discard_usable(struct os_bdev *b)
{
	const struct bdevsw *bdev = bdevsw_lookup(b->vp->v_rdev);

	return !b->readonly && b->secsize == DEV_BSIZE &&
	    bdev != NULL && bdev->d_discard != nodiscard;
}

/*
 * The interface.
 */

static int
nb_io_check(struct os_io *io)
{
	struct os_bdev *b = io->bdev;
	const uint64_t mask = b->secsize - 1;

	if (io->op != OS_IO_READ && b->readonly)
		return io->op == OS_IO_FLUSH ? 0 : EROFS;
	if (io->op == OS_IO_DISCARD && !b->candiscard)
		return EOPNOTSUPP;
	if (((io->offset | io->length) & mask) != 0)
		return EINVAL;
	if (io->offset > b->size || io->length > b->size - io->offset)
		return EIO;
	return 0;
}

void
os_bdev_submit(struct os_io *io)
{
	struct os_bdev *b = io->bdev;
	int error;

	NB_ASSERT_SLEEPABLE();

	error = nb_io_check(io);
	if (error != 0) {
		nb_io_finish(io, error);
		return;
	}

	switch (io->op) {
	case OS_IO_READ:
		nb_io_transfer(io, 0);
		break;
	case OS_IO_WRITE:
		if (nb_pagedaemon()) {
			KASSERT((io->flags & OS_IOF_PREFLUSH) == 0);
			nb_worker_queue(&b->pageout, io);
			break;
		}
		if ((io->flags & OS_IOF_PREFLUSH) == 0 ||
		    !os_bdev_has_write_cache(b)) {
			nb_io_transfer(io, 0);
			break;
		}
		nb_state(io)->step = nb_io_transfer;
		nb_worker_queue(&b->flusher, io);
		break;
	case OS_IO_FLUSH:
		nb_state(io)->step = nb_io_finish;
		nb_worker_queue(&b->flusher, io);
		break;
	case OS_IO_DISCARD:
		nb_worker_queue(&b->discarder, io);
		break;
	default:
		os_panic("os_bdev_submit: op %d", io->op);
	}
}

uint64_t
os_bdev_size(struct os_bdev *b)
{

	return b->size;
}

unsigned int
os_bdev_sector_size(struct os_bdev *b)
{

	return b->secsize;
}

unsigned int
os_bdev_phys_sector_size(struct os_bdev *b)
{

	return b->physsecsize;
}

bool
os_bdev_readonly(struct os_bdev *b)
{

	return b->readonly;
}

bool
os_bdev_has_write_cache(struct os_bdev *b)
{

	return (b->cache & DKCACHE_WRITE) != 0;
}

bool
os_bdev_can_discard(struct os_bdev *b)
{

	return b->candiscard;
}

const char *
os_bdev_name(struct os_bdev *b)
{

	return b->name;
}

/*
 * Attaching.
 */

/* What the driver, or the one below a wedge, takes in one go. */
static unsigned int
nb_maxphys(struct os_bdev *b)
{
	struct disk *dk = disk_find(b->name);
	struct buf buf = {
		.b_dev = b->vp->v_rdev,
		.b_bcount = MAXPHYS,
	};

	if (dk != NULL && dk->dk_driver != NULL &&
	    dk->dk_driver->d_minphys != NULL)
		(*dk->dk_driver->d_minphys)(&buf);
	return rounddown(MIN((unsigned int)buf.b_bcount, MAXPHYS),
	    MAX(b->secsize, PAGE_SIZE));
}

static unsigned int
nb_phys_sector_size(struct os_bdev *b)
{
	struct disk_sectoralign dsa;
	uint64_t size;

	if (VOP_IOCTL(b->vp, DIOCGSECTORALIGN, &dsa, FREAD, NOCRED) != 0)
		return b->secsize;
	size = (uint64_t)dsa.dsa_alignment * b->secsize;
	if (size == 0 || size > MAXPHYS || !powerof2(size))
		return b->secsize;
	return (unsigned int)size;
}

static int
nb_bdev_probe(struct os_bdev *b)
{
	struct dkwedge_info dkw;
	uint64_t nsec;
	int error;

	error = getdisksize(b->vp, &nsec, &b->secsize);
	if (error)
		return error;
	if (b->secsize < DEV_BSIZE || nsec > INT64_MAX / b->secsize)
		return EINVAL;
	b->size = nsec * b->secsize;

	error = getdiskinfo(b->vp, &dkw);
	if (error)
		return error;
	strlcpy(b->name, dkw.dkw_devname, sizeof(b->name));

	/* When the device does not say, behave as if there were a cache. */
	b->cache = 0;
	if (VOP_IOCTL(b->vp, DIOCGCACHE, &b->cache, FREAD, FSCRED) != 0)
		b->cache = DKCACHE_WRITE;

	b->maxphys = nb_maxphys(b);
	if (b->maxphys == 0)
		return EINVAL;
	b->physsecsize = nb_phys_sector_size(b);
	b->candiscard = nb_discard_usable(b);
	return 0;
}

int
nb_bdev_attach(struct vnode *vp, bool readonly, struct os_bdev **bp)
{
	struct os_bdev *b;
	int error;

	if (vp->v_type != VBLK)
		return ENOTBLK;

	b = kmem_zalloc(sizeof(*b), KM_SLEEP);
	b->vp = vp;
	b->readonly = readonly;
	nb_reserve_init(&b->reserve);
	error = nb_bdev_probe(b);
	if (error)
		goto fail;
	error = nb_worker_start(&b->flusher, b, "xfsflush", nb_flush_batch);
	if (error)
		goto fail;
	error = nb_worker_start(&b->discarder, b, "xfstrim", nb_discard_batch);
	if (error)
		goto fail_flusher;
	error = nb_worker_start(&b->pageout, b, "xfspageout", nb_pageout_batch);
	if (error)
		goto fail_discarder;
	*bp = b;
	return 0;

fail_discarder:
	nb_worker_stop(&b->discarder);
fail_flusher:
	nb_worker_stop(&b->flusher);
fail:
	nb_reserve_destroy(&b->reserve);
	kmem_free(b, sizeof(*b));
	return error;
}

void
nb_bdev_detach(struct os_bdev *b)
{

	nb_worker_stop(&b->pageout);
	nb_worker_stop(&b->discarder);
	nb_worker_stop(&b->flusher);
	nb_reserve_destroy(&b->reserve);
	kmem_free(b, sizeof(*b));
}

static int
nb_open_flags(bool readonly)
{

	return readonly ? FREAD : FREAD | FWRITE;
}

static void
nb_vnode_close(struct vnode *vp, bool readonly)
{

	vn_lock(vp, LK_EXCLUSIVE | LK_RETRY);
	(void)VOP_CLOSE(vp, nb_open_flags(readonly), FSCRED);
	vput(vp);
}

struct vnode *
nb_bdev_vnode(struct os_bdev *b)
{

	return b->vp;
}

int
nb_bdev_open(struct vnode *vp, bool readonly, struct os_bdev **bp)
{
	int error;

	if (vp->v_type != VBLK) {
		vrele(vp);
		return ENOTBLK;
	}
	vn_lock(vp, LK_EXCLUSIVE | LK_RETRY);
	error = VOP_OPEN(vp, nb_open_flags(readonly), FSCRED);
	if (error) {
		vput(vp);
		return error;
	}
	VOP_UNLOCK(vp);

	error = nb_bdev_attach(vp, readonly, bp);
	if (error)
		nb_vnode_close(vp, readonly);
	return error;
}

int
os_bdev_open(const char *path, bool readonly, struct os_bdev **bp)
{
	struct vnode *vp;
	int error;

	error = namei_simple_kernel(path, NSM_FOLLOW_NOEMULROOT, &vp);
	if (error)
		return error;
	return nb_bdev_open(vp, readonly, bp);
}

void
os_bdev_close(struct os_bdev *b)
{
	struct vnode *vp = b->vp;
	const bool readonly = b->readonly;

	nb_bdev_detach(b);
	nb_vnode_close(vp, readonly);
}
