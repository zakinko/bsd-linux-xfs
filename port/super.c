/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Mounts
 */

#include <linux/blkdev.h>
#include <linux/errno.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/iomap.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/shrinker.h>
#include <linux/slab.h>

#include "data.h"
#include "sync.h"
#include "xport.h"

static struct file_system_type *xport_fstype;

/* A super block with what else a mount needs of us. */
struct xport_super {
	struct super_block	 xs_sb;
	struct dentry		 xs_root;
	struct file		 xs_bdev_file;
	struct block_device	 xs_bdev;
	struct gendisk		 xs_disk;
	struct backing_dev_info	 xs_bdi;
	struct shrinker		*xs_shrinker;
};

static inline struct xport_super *
xport_super(struct super_block *sb)
{
	return container_of(sb, struct xport_super, xs_sb);
}

int
register_filesystem(struct file_system_type *t)
{
	if (xport_fstype != NULL)
		return -EBUSY;
	xport_fstype = t;
	return 0;
}

int
unregister_filesystem(struct file_system_type *t)
{
	xport_fstype = NULL;
	return 0;
}

int
xport_init(void)
{
	int error;

	xport_sync_init();
	xport_data_init();
	error = xport_bio_start();
	if (error != 0)
		goto no_bio;
	error = xport_ioend_start();
	if (error != 0)
		goto no_ioend;
	error = xport_module_init();
	if (error == 0)
		return 0;

	xport_ioend_stop();
no_ioend:
	xport_bio_stop();
no_bio:
	xport_data_fini();
	return xport_errno_out(error);
}

void
xport_fini(void)
{
	xport_module_exit();
	xport_ioend_stop();
	xport_bio_stop();
	xport_data_fini();
	os_rcu_barrier();
}

/*
 * Devices
 */
struct xport_bdev_file {
	struct file		 bf_file;
	struct block_device	 bf_bdev;
	struct gendisk		 bf_disk;
	struct backing_dev_info	 bf_bdi;
};

struct file *
fs_bdev_file_open_by_path(const char *path, unsigned int mode, void *holder,
    void *sb)
{
	struct xport_bdev_file *bf;
	int error;

	bf = kzalloc(sizeof(*bf), GFP_KERNEL);
	if (bf == NULL)
		return ERR_PTR(-ENOMEM);
	error = os_bdev_open(path, (mode & FMODE_WRITE) == 0,
	    &bf->bf_bdev.bd_os);
	if (error != 0) {
		kfree(bf);
		return ERR_PTR(-error);
	}
	bf->bf_disk.bdi = &bf->bf_bdi;
	bf->bf_bdev.bd_disk = &bf->bf_disk;
	bf->bf_file.f_mode = mode;
	bf->bf_file.f_bdev = &bf->bf_bdev;
	return &bf->bf_file;
}

/* Not called for the device the file system itself is on. */
void
fs_bdev_file_release(struct file *f, struct super_block *sb)
{
	struct xport_bdev_file *bf =
	    container_of(f, struct xport_bdev_file, bf_file);

	os_bdev_close(bf->bf_bdev.bd_os);
	kfree(bf);
}

/*
 * Options
 */
static const struct fs_parameter_spec *
find_param(const struct fs_parameter_spec *spec, const struct fs_parameter *p)
{
	for (; spec->name != NULL; spec++) {
		if (strcmp(spec->name, p->key) != 0)
			continue;
		if ((spec->type == XPORT_PARAM_FLAG) == (p->string == NULL))
			return spec;
	}
	return NULL;
}

static int
parse_enum(const struct constant_table *t, const char *s, u32 *vp)
{
	for (; t->name != NULL; t++) {
		if (strcmp(t->name, s) == 0) {
			*vp = t->value;
			return 0;
		}
	}
	return -EINVAL;
}

int
fs_parse(struct fs_context *fc, const struct fs_parameter_spec *specs,
    struct fs_parameter *p, struct fs_parse_result *res)
{
	const struct fs_parameter_spec *spec = find_param(specs, p);
	int error = 0;

	memset(res, 0, sizeof(*res));
	if (spec == NULL) {
		printk(KERN_ERR "XFS: bad mount option \"%s%s%s\"\n", p->key,
		    p->string != NULL ? "=" : "",
		    p->string != NULL ? p->string : "");
		return -EINVAL;
	}
	if (spec->type == XPORT_PARAM_U32)
		error = kstrtouint(p->string, 0, &res->uint_32);
	else if (spec->type == XPORT_PARAM_ENUM)
		error = parse_enum(spec->names, p->string, &res->uint_32);
	return error != 0 ? error : spec->opt;
}

/* s is one option, and is written to. */
static int
parse_option(struct fs_context *fc, char *s)
{
	struct fs_parameter p;

	p.key = s;
	p.string = strchr(s, '=');
	if (p.string != NULL)
		*p.string++ = '\0';
	return fc->ops->parse_param(fc, &p);
}

static int
parse_options(struct fs_context *fc, const char *options)
{
	char *copy, *s, *next;
	int error = 0;

	if (options == NULL)
		return 0;
	copy = kstrdup(options, GFP_KERNEL);
	if (copy == NULL)
		return -ENOMEM;
	for (s = copy; s != NULL && error == 0; s = next) {
		next = strchr(s, ',');
		if (next != NULL)
			*next++ = '\0';
		if (*s != '\0')
			error = parse_option(fc, s);
	}
	kfree(copy);
	return error;
}

/*
 * Memory pressure: XFS keeps inodes for a while after their last use.
 */
static unsigned long
super_count(struct shrinker *s, struct shrink_control *sc)
{
	struct super_block *sb = s->private_data;

	return sb->s_op->nr_cached_objects(sb, sc);
}

static unsigned long
super_scan(struct shrinker *s, struct shrink_control *sc)
{
	struct super_block *sb = s->private_data;

	return sb->s_op->free_cached_objects(sb, sc);
}

static int
super_shrinker_start(struct xport_super *xs)
{
	struct shrinker *s = shrinker_alloc(0, "xfs-inode:%s", xs->xs_sb.s_id);

	if (s == NULL)
		return -ENOMEM;
	s->count_objects = super_count;
	s->scan_objects = super_scan;
	s->private_data = &xs->xs_sb;
	shrinker_register(s);
	xs->xs_shrinker = s;
	return 0;
}

/*
 * Mount
 */
static struct xport_super *
super_alloc(struct fs_context *fc)
{
	struct xport_super *xs;
	struct super_block *sb;

	xs = kzalloc(sizeof(*xs), GFP_KERNEL);
	if (xs == NULL)
		return NULL;

	xs->xs_disk.bdi = &xs->xs_bdi;
	xs->xs_bdev.bd_os = fc->bdev;
	xs->xs_bdev.bd_dev = fc->dev;
	xs->xs_bdev.bd_disk = &xs->xs_disk;
	xs->xs_bdev_file.f_bdev = &xs->xs_bdev;

	sb = &xs->xs_sb;
	sb->s_type = fc->fs_type;
	sb->s_dev = fc->dev;
	sb->s_bdev = &xs->xs_bdev;
	sb->s_bdev_file = &xs->xs_bdev_file;
	sb->s_bdi = &xs->xs_bdi;
	sb->s_flags = fc->sb_flags;
	sb->s_os = fc->mnt;
	snprintf(sb->s_id, sizeof(sb->s_id), "%s", os_bdev_name(fc->bdev));
	init_rwsem(&sb->s_umount);
	init_rwsem(&sb->s_rename);
	spin_lock_init(&sb->s_inode_list_lock);
	INIT_LIST_HEAD(&sb->s_inodes);
	return xs;
}

/* kill_sb frees s_fs_info, which looks at the super block one last time. */
static void
super_free(struct super_block *sb)
{
	if (xport_super(sb)->xs_shrinker != NULL)
		shrinker_free(xport_super(sb)->xs_shrinker);
	sb->s_type->kill_sb(sb);
	up_write(&sb->s_umount);
	kfree(xport_super(sb));
}

int
get_tree_bdev(struct fs_context *fc,
    int (*fill)(struct super_block *, struct fs_context *))
{
	struct xport_super *xs = super_alloc(fc);
	struct super_block *sb;
	int error;

	if (xs == NULL)
		return -ENOMEM;
	sb = &xs->xs_sb;
	sb->s_fs_info = fc->s_fs_info;
	fc->s_fs_info = NULL;

	down_write(&sb->s_umount);
	error = fill(sb, fc);
	if (error == 0)
		error = super_shrinker_start(xs);
	if (error != 0) {
		super_free(sb);
		return error;
	}
	sb->s_flags |= SB_ACTIVE;
	fc->root = sb->s_root;
	up_write(&sb->s_umount);
	return 0;
}

struct dentry *
d_make_root(struct inode *ip)
{
	struct xport_super *xs = xport_super(ip->i_sb);

	xs->xs_root.d_inode = ip;
	xs->xs_root.d_parent = &xs->xs_root;
	xs->xs_root.d_sb = ip->i_sb;
	return &xs->xs_root;
}

int
xport_mount(const struct xport_mount_args *args, struct super_block **sbp)
{
	struct fs_context fc;
	int error;

	if (xport_fstype == NULL)
		return ENXIO;
	memset(&fc, 0, sizeof(fc));
	fc.fs_type = xport_fstype;
	fc.bdev = args->bdev;
	fc.mnt = args->mnt;
	fc.dev = args->dev;
	fc.sb_flags = (args->readonly ? SB_RDONLY : 0) |
	    (args->quiet ? SB_SILENT : 0) |
	    (args->noatime ? SB_NOATIME : 0);
	error = xport_fstype->init_fs_context(&fc);
	if (error != 0)
		return xport_errno_out(error);
	error = parse_options(&fc, args->options);
	if (error == 0)
		error = fc.ops->get_tree(&fc);
	fc.ops->free(&fc);
	if (error == 0)
		*sbp = fc.root->d_sb;
	return xport_errno_out(error);
}

int
xport_remount(struct super_block *sb, const char *options, bool readonly)
{
	struct fs_context fc;
	int error;

	memset(&fc, 0, sizeof(fc));
	fc.fs_type = xport_fstype;
	fc.root = sb->s_root;
	fc.sb_flags = (sb->s_flags & ~SB_RDONLY) | (readonly ? SB_RDONLY : 0);
	error = xport_fstype->init_fs_context(&fc);
	if (error != 0)
		return xport_errno_out(error);
	error = parse_options(&fc, options);
	if (error == 0) {
		down_write(&sb->s_umount);
		error = fc.ops->reconfigure(&fc);
		if (error == 0)
			sb->s_flags = fc.sb_flags;
		up_write(&sb->s_umount);
	}
	fc.ops->free(&fc);
	return xport_errno_out(error);
}

/* s_umount is held for writing. */
void
kill_block_super(struct super_block *sb)
{
	struct inode *root;

	if (sb->s_root == NULL)
		return;		/* it was never mounted */
	sync_filesystem(sb);
	sb->s_flags &= ~SB_ACTIVE;
	root = d_inode(sb->s_root);
	sb->s_root = NULL;
	iput(root);
	evict_inodes(sb);
	sb->s_op->put_super(sb);
	WARN_ON(!list_empty(&sb->s_inodes));
}

void
xport_unmount(struct super_block *sb)
{
	down_write(&sb->s_umount);
	super_free(sb);
}

void
sync_inodes_sb(struct super_block *sb)
{
	(void)os_mount_sync_data(sb->s_os);
}

int
sync_filesystem(struct super_block *sb)
{
	int error, error2;

	if (sb_rdonly(sb))
		return 0;
	error = -os_mount_sync_data(sb->s_os);
	error2 = sb->s_op->sync_fs(sb, 1);
	return error != 0 ? error : error2;
}

int
xport_statfs(struct super_block *sb, struct kstatfs *st)
{
	memset(st, 0, sizeof(*st));
	return xport_errno_out(sb->s_op->statfs(sb->s_root, st));
}

int
xport_sync(struct super_block *sb)
{
	int error;

	down_read(&sb->s_umount);
	error = sync_filesystem(sb);
	up_read(&sb->s_umount);
	return xport_errno_out(error);
}

/*
 * Text output.  Nothing is ever cut in the middle: once something has not
 * fit, count is size and stays there.
 */
void
seq_printf(struct seq_file *m, const char *fmt, ...)
{
	va_list ap;
	int n;

	if (m->count >= m->size)
		return;
	va_start(ap, fmt);
	n = vsnprintf(m->buf + m->count, m->size - m->count, fmt, ap);
	va_end(ap);
	if (n < 0 || (size_t)n >= m->size - m->count)
		m->count = m->size;
	else
		m->count += n;
}

void
seq_puts(struct seq_file *m, const char *s)
{
	seq_printf(m, "%s", s);
}

void
seq_putc(struct seq_file *m, char c)
{
	seq_printf(m, "%c", c);
}

void
seq_show_option(struct seq_file *m, const char *name, const char *value)
{
	seq_printf(m, ",%s=%s", name, value);
}
