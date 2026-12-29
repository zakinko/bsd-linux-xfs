/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * XFS as the vnode layer sees it.
 *
 * The kernel's headers and those of port/linux both define struct timespec's
 * relatives, dev_t encodings, DT_* and much else, so no file can include
 * both.  nb_inode.c is on the side of port/, nb_vfsops.c and nb_vnops.c are
 * on that of the kernel, and here is what they say to each other, in types
 * that mean the same to both.
 *
 * All functions return 0 or a positive errno.
 */

#ifndef _OS_NETBSD_NB_XFS_H_
#define _OS_NETBSD_NB_XFS_H_

struct inode;
struct os_bdev;
struct os_mount;
struct os_vnode;
struct super_block;

struct nb_time {
	int64_t		 sec;
	uint32_t	 nsec;
};

struct nb_attr {
	uint64_t	 ino;
	uint64_t	 size;
	uint64_t	 blocks;	/* of 512 bytes */
	uint64_t	 change;
	struct nb_time	 atime;
	struct nb_time	 mtime;
	struct nb_time	 ctime;
	struct nb_time	 btime;
	uint32_t	 mode;
	uint32_t	 nlink;
	uint32_t	 uid;
	uint32_t	 gid;
	uint32_t	 rmajor;
	uint32_t	 rminor;
	uint32_t	 blksize;
	uint32_t	 gen;
	bool		 immutable;	/* from nb_inode_getattr() only */
	bool		 append;
	bool		 nodump;
};

/* The flags that nb_inode_setflags() can change. */
#define NB_FLAG_IMMUTABLE	0x01
#define NB_FLAG_APPEND		0x02
#define NB_FLAG_NODUMP		0x04
#define NB_FLAGS		0x07

/* What nb_inode_setattr() is to change. */
#define NB_SET_MODE	0x01
#define NB_SET_UID	0x02
#define NB_SET_GID	0x04
#define NB_SET_SIZE	0x08
#define NB_SET_ATIME	0x10
#define NB_SET_MTIME	0x20


struct nb_space {
	uint64_t	 blocks;
	uint64_t	 bfree;
	uint64_t	 bavail;
	uint64_t	 files;
	uint64_t	 ffree;
	uint32_t	 bsize;
};

/* From disk on, or a hole if bdev is NULL, for length bytes. */
struct nb_map {
	struct os_bdev	*bdev;
	uint64_t	 disk;
	uint64_t	 length;
};

/* An access control list; tags and permissions are as in sys/acl.h. */
struct nb_ace {
	uint32_t	 tag;
	uint32_t	 id;
	uint32_t	 perm;
};

/*
 * Pages on their way to the disk: struct xport_wb, with room for what port/
 * keeps in it.  done is told as xport_writeback() says.
 */
struct nb_wb {
	uint64_t	 pos;
	size_t		 len;
	void		*data;
	void		(*done)(struct nb_wb *, int error);
	uint64_t	 port[8];

	/* for the caller */
	struct vnode	*vp;
	unsigned int	 npages;	/* of the file */
	unsigned int	 nmapped;	/* and those past its end */
};

/* Says whether there was room.  pos is where this entry is. */
typedef bool nb_dirent_fn(void *arg, const char *name, size_t len,
    uint64_t pos, uint64_t ino, unsigned int type);

/* nb_inode.c */
int	 nb_super_mount(struct os_bdev *, struct os_mount *, const char *options,
	    uint64_t dev, bool readonly, bool noatime, struct super_block **);
int	 nb_super_space(struct super_block *, struct nb_space *);
uint64_t nb_super_rootino(struct super_block *);

void	 nb_inode_hold(struct inode *);
void	 nb_inode_rele(struct inode *);
uint64_t nb_inode_ino(struct inode *);
void	 nb_inode_attr(struct inode *, struct nb_attr *);
int	 nb_inode_getattr(struct inode *, struct nb_attr *);
int	 nb_inode_map(struct inode *, uint64_t pos, uint64_t len,
	    struct nb_map *);
int	 nb_inode_readdir(struct inode *, uint64_t *pos, nb_dirent_fn *,
	    void *arg);
int	 nb_inode_acl(struct inode *, bool dflt, struct nb_ace *,
	    unsigned int max, unsigned int *countp);
int	 nb_inode_set_acl(struct inode *, bool dflt, const struct nb_ace *,
	    unsigned int count);
int	 nb_inode_create(struct inode *dir, const char *name, size_t len,
	    uint32_t mode, uint32_t rmajor, uint32_t rminor, struct inode **);
int	 nb_inode_rename(struct inode *sdir, const char *sname, size_t slen,
	    struct inode *tdir, const char *tname, size_t tlen);
int	 nb_inode_setattr(struct inode *, unsigned int what,
	    const struct nb_attr *);
int	 nb_inode_setflags(struct inode *, unsigned int flags);
int	 nb_inode_write(struct inode *, struct os_uio *, int64_t *pos,
	    size_t len, bool append, bool dsync, bool sync, size_t *done);
int	 nb_inode_allocate(struct inode *, int64_t pos, int64_t len);
int	 nb_inode_punch(struct inode *, int64_t pos, int64_t len);
int	 nb_inode_writeback(struct inode *, struct nb_wb *);
int	 nb_inode_writeback_nowait(struct inode *, struct nb_wb *);
void	 nb_inode_free(char *);

/* port/xport.h; nb_inode.c includes both, which checks these. */
int	 xport_remount(struct super_block *, const char *options,
	    bool readonly);
void	 xport_unmount(struct super_block *);
int	 xport_sync(struct super_block *);
bool	 xport_nocase(struct super_block *);
int	 xport_iget(struct super_block *, uint64_t ino, struct inode **);
int	 xport_inode_attach(struct inode *, struct os_vnode *);
void	 xport_inode_detach(struct inode *);
bool	 xport_inode_dontcache(const struct inode *);
void	 xport_inode_open_write(struct inode *);
void	 xport_inode_close_write(struct inode *);
void	 xport_release(struct inode *, bool written);
int	 xport_lookup(struct inode *dir, const char *name, size_t len,
	    struct inode **);
int	 xport_symlink(struct inode *dir, const char *name, size_t len,
	    const char *target, struct inode **);
int	 xport_link(struct inode *dir, const char *name, size_t len,
	    struct inode *);
int	 xport_remove(struct inode *dir, const char *name, size_t len,
	    bool isdir);
int	 xport_readlink(struct inode *, char **);
int	 xport_getxattr(struct inode *, const char *name, void *buf,
	    size_t *size);
int	 xport_listxattr(struct inode *, char *buf, size_t *size);
int	 xport_setxattr(struct inode *, const char *name, const void *value,
	    size_t size, int flags);
int	 xport_read(struct inode *, struct os_uio *, int64_t *pos, size_t len,
	    size_t *done);
void	 xport_size_raise(struct inode *, int64_t size);
void	 xport_read_fault_enter(struct inode *);
void	 xport_read_fault_exit(struct inode *);
int	 xport_write_fault(struct inode *, int64_t pos, size_t len,
	    int (*ready)(void *arg), void *arg);
int	 xport_fsync(struct inode *, int64_t start, int64_t end,
	    bool dataonly);

#endif /* _OS_NETBSD_NB_XFS_H_ */
