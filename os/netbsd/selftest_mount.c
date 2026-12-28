/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Mounts an image read-only below the vnode layer, reads everything in it and
 * adds it up.  ci/run.sh knows what the sums should be.
 *
 * This is written in terms of port/ only, since the kernel's headers and
 * those in port/linux do not go together.
 */

#include <linux/bio.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/minmax.h>
#include <linux/slab.h>
#include <linux/stat.h>

#include "xport.h"
#include "selftest_mount.h"

#define ST_CHUNK	(64 * 1024)
#define ST_ADLER	65521U

/* A directory still to be read. */
struct st_dir {
	struct st_dir	*next;
	struct inode	*ip;
};

struct st_name {
	struct st_name	*next;
	u64		 ino;
	size_t		 len;
	char		 str[];
};

struct st_names {
	struct dir_context	 ctx;
	struct st_name		*first;
	bool			 failed;
};

struct st_walk {
	struct st_dir	*dirs;
	void		*chunk;
	unsigned long	 ndirs;
	unsigned long	 nfiles;
	unsigned long	 nothers;
	u64		 bytes;
	u64		 sum;		/* of the Adler-32 of each file */
};

static u32
st_adler(u32 sum, const u8 *p, size_t len)
{
	u32 a = sum & 0xffff, b = sum >> 16;

	while (len-- > 0) {
		a = (a + *p++) % ST_ADLER;
		b = (b + a) % ST_ADLER;
	}
	return b << 16 | a;
}

/* Reads up to len bytes at pos and says how many. */
static int
st_read_some(struct inode *ip, u64 pos, size_t len, void *buf, size_t *done)
{
	struct iomap map;
	u64 off;
	int error;

	error = xport_read_map(ip, pos, len, &map);
	if (error != 0)
		return error;
	off = pos - map.offset;
	*done = min_t(u64, map.length - off, len);
	if (map.type != IOMAP_MAPPED) {
		memset(buf, 0, *done);
		return 0;
	}
	return xport_errno_out(bdev_rw_virt(map.bdev, (map.addr + off) >> 9,
	    buf, roundup(*done, 4096), REQ_OP_READ));
}

static int
st_read_file(struct st_walk *w, struct inode *ip)
{
	const u64 size = i_size_read(ip);
	u32 sum = 1;
	size_t n;
	u64 pos;
	int error;

	for (pos = 0; pos < size; pos += n) {
		error = st_read_some(ip, pos, min_t(u64, size - pos, ST_CHUNK),
		    w->chunk, &n);
		if (error != 0)
			return error;
		sum = st_adler(sum, w->chunk, n);
	}
	w->nfiles++;
	w->bytes += size;
	w->sum += sum;
	return 0;
}

static int
st_read_link(struct st_walk *w, struct inode *ip)
{
	char *target;
	int error;

	error = xport_readlink(ip, &target);
	if (error != 0)
		return error;
	w->sum += st_adler(1, (const u8 *)target, strlen(target));
	w->nothers++;
	kfree(target);
	return 0;
}

/* Takes over the reference if it is a directory. */
static int
st_visit(struct st_walk *w, struct inode *ip)
{
	struct st_dir *d;
	struct kstat st;
	int error;

	error = xport_getattr(ip, &st);
	if (error != 0)
		goto out;
	if (st.ino != ip->i_ino || st.mode != ip->i_mode) {
		error = EIO;
		goto out;
	}
	if (S_ISDIR(ip->i_mode)) {
		d = kmalloc(sizeof(*d), GFP_KERNEL);
		if (d == NULL) {
			error = ENOMEM;
			goto out;
		}
		d->ip = ip;
		d->next = w->dirs;
		w->dirs = d;
		w->ndirs++;
		return 0;
	}
	if (S_ISREG(ip->i_mode))
		error = st_read_file(w, ip);
	else if (S_ISLNK(ip->i_mode))
		error = st_read_link(w, ip);
	else
		w->nothers++;
out:
	iput(ip);
	return error;
}

static bool
st_add_name(struct dir_context *ctx, const char *str, int len, loff_t pos,
    u64 ino, unsigned int type)
{
	struct st_names *l = container_of(ctx, struct st_names, ctx);
	struct st_name *n;

	if ((len == 1 && str[0] == '.') ||
	    (len == 2 && str[0] == '.' && str[1] == '.'))
		return true;
	n = kmalloc(sizeof(*n) + len, GFP_NOFS);
	if (n == NULL) {
		l->failed = true;
		return false;
	}
	n->ino = ino;
	n->len = len;
	memcpy(n->str, str, len);
	n->next = l->first;
	l->first = n;
	return true;
}

static int
st_visit_name(struct st_walk *w, struct inode *dir, const struct st_name *n)
{
	struct inode *ip;
	int error;

	error = xport_lookup(dir, n->str, n->len, &ip);
	if (error != 0)
		return error;
	if (ip->i_ino != n->ino) {
		iput(ip);
		return EIO;
	}
	return st_visit(w, ip);
}

static int
st_read_dir(struct st_walk *w, struct inode *dir)
{
	struct st_names l = { .ctx = { .actor = st_add_name } };
	struct st_name *n;
	int error;

	error = xport_readdir(dir, &l.ctx);
	if (error == 0 && l.failed)
		error = ENOMEM;
	while ((n = l.first) != NULL) {
		l.first = n->next;
		if (error == 0)
			error = st_visit_name(w, dir, n);
		kfree(n);
	}
	return error;
}

/* The object of the system's is not looked at, but there must be one. */
static int
st_read_attached(struct st_walk *w, struct st_dir *d)
{
	int error;

	error = xport_inode_attach(d->ip, (struct os_vnode *)d);
	if (error != 0)
		return error;
	error = st_read_dir(w, d->ip);
	xport_inode_detach(d->ip);
	return error;
}

static int
st_walk(struct super_block *sb)
{
	struct st_walk w = { .dirs = NULL };
	struct st_dir *d;
	struct inode *root;
	int error;

	w.chunk = kmalloc(ST_CHUNK, GFP_KERNEL);
	if (w.chunk == NULL)
		return ENOMEM;
	root = igrab(d_inode(sb->s_root));
	error = root == NULL ? EIO : st_visit(&w, root);
	while ((d = w.dirs) != NULL) {
		w.dirs = d->next;
		if (error == 0)
			error = st_read_attached(&w, d);
		iput(d->ip);
		kfree(d);
	}
	kfree(w.chunk);
	if (error == 0)
		printk(KERN_INFO "xfs walk: dirs %lu files %lu others %lu "
		    "bytes %llu sum %llu\n", w.ndirs, w.nfiles, w.nothers,
		    (unsigned long long)w.bytes, (unsigned long long)w.sum);
	return error;
}

int
nb_st_mount(const char *device)
{
	struct xport_mount_args args = { .dev = 1, .readonly = true };
	struct super_block *sb;
	int error;

	error = os_bdev_open(device, true, &args.bdev);
	if (error != 0)
		return error;
	error = xport_mount(&args, &sb);
	if (error == 0) {
		error = st_walk(sb);
		xport_unmount(sb);
	}
	os_bdev_close(args.bdev);
	if (error != 0)
		printk(KERN_ERR "xfs walk: %s: error %d\n", device, error);
	return error;
}
