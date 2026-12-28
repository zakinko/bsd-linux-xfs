/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Operations on names.  linux/dcache.h says how XFS is given them.
 *
 * The locks: see s_rename in linux/fs.h.  A directory is locked while a name
 * in it is looked up or changed.  A directory that is to go is locked too,
 * after its parent, so that nobody puts a file into it at the last moment.
 */

#include <linux/err.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/limits.h>
#include <linux/minmax.h>
#include <linux/string.h>

#include "xport.h"

/* A name in a directory, with the arguments XFS wants to have it in. */
struct name {
	struct dentry	 n_entry;
	struct dentry	 n_parent;
};

static void
name_init(struct name *n, struct inode *dir, const char *name, size_t len)
{
	memset(n, 0, sizeof(*n));
	n->n_parent.d_inode = dir;
	n->n_parent.d_sb = dir->i_sb;
	n->n_entry.d_parent = &n->n_parent;
	n->n_entry.d_sb = dir->i_sb;
	n->n_entry.d_name.name = (const unsigned char *)name;
	n->n_entry.d_name.len = len;
}

static struct inode *
name_dir(const struct name *n)
{
	return n->n_parent.d_inode;
}

static int
name_check(const struct inode *dir, size_t len)
{
	if (len == 0)
		return EINVAL;
	if (len > NAME_MAX)
		return ENAMETOOLONG;
	return S_ISDIR(dir->i_mode) ? 0 : ENOTDIR;
}

/* The directory is locked.  Leaves a reference in n_entry, or ENOENT. */
static int
name_find(struct name *n)
{
	struct inode *dir = name_dir(n);
	struct dentry *res = dir->i_op->lookup(dir, &n->n_entry, 0);

	if (IS_ERR(res))
		return xport_errno_out(PTR_ERR(res));
	return n->n_entry.d_inode == NULL ? ENOENT : 0;
}

int
xport_lookup(struct inode *dir, const char *name, size_t len,
    struct inode **ipp)
{
	struct name n;
	int error;

	error = name_check(dir, len);
	if (error != 0)
		return error;
	name_init(&n, dir, name, len);
	inode_lock_shared(dir);
	error = name_find(&n);
	inode_unlock_shared(dir);
	if (error == 0)
		*ipp = n.n_entry.d_inode;
	return error;
}

/*
 * May a name be added to the directory, or taken from it?  It is locked.
 */
static int
dir_check(const struct inode *dir, bool add)
{
	if (sb_rdonly(dir->i_sb))
		return EROFS;
	if (dir->i_nlink == 0)
		return ENOENT;		/* it has been removed */
	if (IS_IMMUTABLE(dir) || (IS_APPEND(dir) && !add))
		return EPERM;
	return 0;
}

/* The same for the file whose name it is. */
static int
file_check(const struct inode *ip)
{
	return IS_IMMUTABLE(ip) || IS_APPEND(ip) ? EPERM : 0;
}

/* The name is new.  XFS relies on it. */
static int
name_add_check(struct name *n)
{
	int error = dir_check(name_dir(n), true);

	if (error != 0)
		return error;
	error = name_find(n);
	if (error == 0) {
		iput(n->n_entry.d_inode);
		n->n_entry.d_inode = NULL;
		return EEXIST;
	}
	return error == ENOENT ? 0 : error;
}

static bool
too_many_links(const struct inode *ip)
{
	unsigned int max = ip->i_sb->s_max_links;

	return max != 0 && ip->i_nlink >= max;
}

static int
do_create(struct name *n, umode_t mode, dev_t rdev)
{
	struct inode *dir = name_dir(n);
	const struct inode_operations *op = dir->i_op;

	switch (mode & S_IFMT) {
	case S_IFDIR:
		if (too_many_links(dir))
			return EMLINK;
		/* NULL, or an error */
		return xport_errno_out(PTR_ERR(op->mkdir(&nop_mnt_idmap, dir,
		    &n->n_entry, mode)));
	case S_IFREG:
		return xport_errno_out(op->create(&nop_mnt_idmap, dir,
		    &n->n_entry, mode));
	case S_IFCHR:
	case S_IFBLK:
	case S_IFIFO:
	case S_IFSOCK:
		return xport_errno_out(op->mknod(&nop_mnt_idmap, dir,
		    &n->n_entry, mode, rdev));
	default:
		return EINVAL;
	}
}

int
xport_create(struct inode *dir, const char *name, size_t len, umode_t mode,
    dev_t rdev, struct inode **ipp)
{
	struct name n;
	int error;

	error = name_check(dir, len);
	if (error != 0)
		return error;
	name_init(&n, dir, name, len);
	inode_lock(dir);
	error = name_add_check(&n);
	if (error == 0)
		error = do_create(&n, mode, rdev);
	inode_unlock(dir);
	if (error == 0)
		*ipp = n.n_entry.d_inode;
	return error;
}

int
xport_symlink(struct inode *dir, const char *name, size_t len,
    const char *target, struct inode **ipp)
{
	struct name n;
	int error;

	error = name_check(dir, len);
	if (error != 0)
		return error;
	if (target[0] == '\0')
		return ENOENT;
	name_init(&n, dir, name, len);
	inode_lock(dir);
	error = name_add_check(&n);
	if (error == 0)
		error = xport_errno_out(dir->i_op->symlink(&nop_mnt_idmap,
		    dir, &n.n_entry, target));
	inode_unlock(dir);
	if (error == 0)
		*ipp = n.n_entry.d_inode;
	return error;
}

/* Both are locked.  XFS takes a reference to the file for the name. */
static int
do_link(struct name *n, struct inode *ip)
{
	struct dentry old;
	int error;

	if (ip->i_nlink == 0)
		return ENOENT;
	if (file_check(ip) != 0)
		return EPERM;
	if (too_many_links(ip))
		return EMLINK;
	memset(&old, 0, sizeof(old));
	old.d_inode = ip;
	old.d_sb = ip->i_sb;
	error = name_dir(n)->i_op->link(&old, name_dir(n), &n->n_entry);
	if (error == 0)
		iput(ip);
	return xport_errno_out(error);
}

int
xport_link(struct inode *dir, const char *name, size_t len, struct inode *ip)
{
	struct name n;
	int error;

	error = name_check(dir, len);
	if (error != 0)
		return error;
	if (dir->i_sb != ip->i_sb)
		return EXDEV;
	if (S_ISDIR(ip->i_mode))
		return EPERM;
	name_init(&n, dir, name, len);
	inode_lock(dir);
	error = name_add_check(&n);
	if (error == 0) {
		inode_lock(ip);
		error = do_link(&n, ip);
		inode_unlock(ip);
	}
	inode_unlock(dir);
	return error;
}

/* The directory is locked. */
static int
do_remove(struct name *n, bool isdir)
{
	struct inode *dir = name_dir(n), *ip = n->n_entry.d_inode;
	int error;

	if ((S_ISDIR(ip->i_mode) != 0) != isdir)
		return isdir ? ENOTDIR : EISDIR;
	inode_lock(ip);
	error = file_check(ip);
	if (error == 0)
		error = xport_errno_out(isdir ?
		    dir->i_op->rmdir(dir, &n->n_entry) :
		    dir->i_op->unlink(dir, &n->n_entry));
	inode_unlock(ip);
	return error;
}

int
xport_remove(struct inode *dir, const char *name, size_t len, bool isdir)
{
	struct super_block *sb = dir->i_sb;
	struct name n;
	int error;

	error = name_check(dir, len);
	if (error != 0)
		return error;
	name_init(&n, dir, name, len);
	down_read(&sb->s_rename);
	inode_lock(dir);
	error = dir_check(dir, false);
	if (error == 0)
		error = name_find(&n);
	if (error == 0)
		error = do_remove(&n, isdir);
	inode_unlock(dir);
	up_read(&sb->s_rename);
	iput(n.n_entry.d_inode);	/* this may do much work */
	return error;
}

/*
 * Rename
 */
struct rename {
	struct name	 r_src;
	struct name	 r_dst;		/* no inode if the name is free */
	unsigned int	 r_flags;
};

static struct inode *
parent_of(struct inode *dir)
{
	struct name n;

	name_init(&n, dir, "..", 2);
	return name_find(&n) == 0 ? n.n_entry.d_inode : NULL;
}

/*
 * Is dir the same as top or below it?  s_rename is held for writing, so
 * nothing moves.  On a damaged disk the way up may be a circle; mark is a
 * directory we have been to, a new one after each power of two of steps.
 */
static int
dir_is_below(struct inode *dir, const struct inode *top, bool *below)
{
	const struct inode *root = d_inode(dir->i_sb->s_root);
	struct inode *up;
	u64 mark = 0, steps = 0, next = 1;

	ihold(dir);
	while (dir != root && dir != top) {
		if (dir->i_ino == mark) {
			iput(dir);
			return ELOOP;
		}
		if (++steps == next) {
			mark = dir->i_ino;
			next *= 2;
		}
		up = parent_of(dir);
		iput(dir);
		if (up == NULL)
			return EIO;
		dir = up;
	}
	*below = dir == top;
	iput(dir);
	return 0;
}

static int
move_check(const struct inode *ip, struct inode *newdir)
{
	bool below = false;
	int error;

	if (ip == NULL || !S_ISDIR(ip->i_mode))
		return 0;
	error = dir_is_below(newdir, ip, &below);
	if (error != 0)
		return error;
	return below ? EINVAL : 0;
}

/* The two files fit, and may go where they are to. */
static int
rename_types(const struct inode *ip, const struct inode *over,
    unsigned int flags)
{
	if (file_check(ip) != 0 || (over != NULL && file_check(over) != 0))
		return EPERM;
	if (over == NULL || (flags & RENAME_EXCHANGE))
		return 0;
	if (S_ISDIR(ip->i_mode) && !S_ISDIR(over->i_mode))
		return ENOTDIR;
	if (!S_ISDIR(ip->i_mode) && S_ISDIR(over->i_mode))
		return EISDIR;
	return 0;
}

static int
rename_links(const struct inode *sdir, const struct inode *tdir,
    const struct inode *ip, const struct inode *over, unsigned int flags)
{
	bool in, out;

	if (sdir == tdir)
		return 0;
	in = S_ISDIR(ip->i_mode) && (over == NULL || !S_ISDIR(over->i_mode));
	out = (flags & RENAME_EXCHANGE) && S_ISDIR(over->i_mode) &&
	    !S_ISDIR(ip->i_mode);
	return (in && too_many_links(tdir)) || (out && too_many_links(sdir)) ?
	    EMLINK : 0;
}

/* The directories are locked. */
static int
rename_find(struct rename *r)
{
	struct inode *sdir = name_dir(&r->r_src), *tdir = name_dir(&r->r_dst);
	int error;

	error = dir_check(sdir, false);
	if (error == 0)
		error = dir_check(tdir, true);
	if (error == 0)
		error = name_find(&r->r_src);
	if (error != 0)
		return error;
	error = name_find(&r->r_dst);
	if (error == ENOENT)
		return (r->r_flags & RENAME_EXCHANGE) ? ENOENT : 0;
	if (error != 0)
		return error;
	if (r->r_flags & RENAME_NOREPLACE)
		return EEXIST;
	return dir_check(tdir, false);	/* a name goes away there */
}

static int
rename_check(struct rename *r)
{
	struct inode *sdir = name_dir(&r->r_src), *tdir = name_dir(&r->r_dst);
	struct inode *ip = r->r_src.n_entry.d_inode;
	struct inode *over = r->r_dst.n_entry.d_inode;
	int error;

	if (sdir != tdir) {
		error = move_check(ip, tdir);
		if (error == 0 && over != NULL) {
			error = move_check(over, sdir);
			if (error == EINVAL && !(r->r_flags & RENAME_EXCHANGE))
				error = ENOTEMPTY;
		}
		if (error != 0)
			return error;
	}
	error = rename_types(ip, over, r->r_flags);
	if (error == 0)
		error = rename_links(sdir, tdir, ip, over, r->r_flags);
	return error;
}

/* Directories first, otherwise by address.  Either may be NULL. */
static bool
locks_before(const struct inode *a, const struct inode *b)
{
	bool adir = S_ISDIR(a->i_mode), bdir = S_ISDIR(b->i_mode);

	return adir != bdir ? adir : (uintptr_t)a < (uintptr_t)b;
}

static void
lock_two(struct inode *a, struct inode *b)
{
	if (a != NULL && b != NULL && locks_before(b, a))
		swap(a, b);
	if (a != NULL)
		inode_lock(a);
	if (b != NULL && b != a)
		inode_lock_nested(b, I_MUTEX_NONDIR2);
}

static void
unlock_two(struct inode *a, struct inode *b)
{
	if (a != NULL)
		inode_unlock(a);
	if (b != NULL && b != a)
		inode_unlock(b);
}

/* s_rename and the directories are locked. */
static int
do_rename(struct rename *r)
{
	struct inode *sdir = name_dir(&r->r_src), *tdir = name_dir(&r->r_dst);
	struct inode *ip, *over;
	int error;

	error = rename_find(r);
	if (error != 0)
		return error;
	ip = r->r_src.n_entry.d_inode;
	over = r->r_dst.n_entry.d_inode;
	if (ip == over)
		return 0;	/* two names of a file: nothing happens */
	error = rename_check(r);
	if (error != 0)
		return error;

	lock_two(ip, over);
	error = xport_errno_out(sdir->i_op->rename(&nop_mnt_idmap, sdir,
	    &r->r_src.n_entry, tdir, &r->r_dst.n_entry, r->r_flags));
	unlock_two(ip, over);
	return error;
}

static int
rename_flags_check(unsigned int flags)
{
	if (flags & ~(RENAME_NOREPLACE | RENAME_EXCHANGE | RENAME_WHITEOUT))
		return EINVAL;
	if ((flags & RENAME_EXCHANGE) &&
	    (flags & (RENAME_NOREPLACE | RENAME_WHITEOUT)))
		return EINVAL;
	return 0;
}

int
xport_rename(struct inode *sdir, const char *sname, size_t slen,
    struct inode *tdir, const char *tname, size_t tlen, unsigned int flags)
{
	struct super_block *sb = sdir->i_sb;
	struct rename r;
	int error;

	error = rename_flags_check(flags);
	if (error == 0)
		error = name_check(sdir, slen);
	if (error == 0)
		error = name_check(tdir, tlen);
	if (error != 0)
		return error;
	if (sb != tdir->i_sb)
		return EXDEV;

	name_init(&r.r_src, sdir, sname, slen);
	name_init(&r.r_dst, tdir, tname, tlen);
	r.r_flags = flags;
	if (sdir == tdir)
		down_read(&sb->s_rename);
	else
		down_write(&sb->s_rename);
	lock_two(sdir, tdir);
	error = do_rename(&r);
	unlock_two(sdir, tdir);
	if (sdir == tdir)
		up_read(&sb->s_rename);
	else
		up_write(&sb->s_rename);
	iput(r.r_src.n_entry.d_inode);
	iput(r.r_dst.n_entry.d_inode);
	return error;
}
