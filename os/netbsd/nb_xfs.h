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
};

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

/* Says whether there was room.  pos is where this entry is. */
typedef bool nb_dirent_fn(void *arg, const char *name, size_t len,
    uint64_t pos, uint64_t ino, unsigned int type);

/* nb_inode.c */
int	 nb_super_mount(struct os_bdev *, struct os_mount *, const char *options,
	    uint64_t dev, struct super_block **);
int	 nb_super_space(struct super_block *, struct nb_space *);
uint64_t nb_super_rootino(struct super_block *);

void	 nb_inode_rele(struct inode *);
uint64_t nb_inode_ino(struct inode *);
void	 nb_inode_attr(struct inode *, struct nb_attr *);
int	 nb_inode_getattr(struct inode *, struct nb_attr *);
int	 nb_inode_map(struct inode *, uint64_t pos, uint64_t len,
	    struct nb_map *);
int	 nb_inode_readdir(struct inode *, uint64_t *pos, nb_dirent_fn *,
	    void *arg);
int	 nb_inode_acl(struct inode *, struct nb_ace *, unsigned int max,
	    unsigned int *countp);
void	 nb_inode_free(char *);

/* port/xport.h; nb_inode.c includes both, which checks these. */
void	 xport_unmount(struct super_block *);
int	 xport_iget(struct super_block *, uint64_t ino, struct inode **);
int	 xport_inode_attach(struct inode *, struct os_vnode *);
void	 xport_inode_detach(struct inode *);
bool	 xport_inode_dontcache(const struct inode *);
int	 xport_lookup(struct inode *dir, const char *name, size_t len,
	    struct inode **);
int	 xport_readlink(struct inode *, char **);
int	 xport_getxattr(struct inode *, const char *name, void *buf,
	    size_t *size);
int	 xport_listxattr(struct inode *, char *buf, size_t *size);

#endif /* _OS_NETBSD_NB_XFS_H_ */
