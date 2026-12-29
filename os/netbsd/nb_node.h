/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Mounts and vnodes.
 */

#ifndef _OS_NETBSD_NB_NODE_H_
#define _OS_NETBSD_NB_NODE_H_

#include "nb_impl.h"
#include "nb_xfs.h"

#include <sys/acl.h>
#include <sys/kauth.h>
#include <sys/lockf.h>
#include <sys/mount.h>
#include <sys/queue.h>
#include <sys/vnode.h>

#include <miscfs/genfs/genfs.h>
#include <miscfs/genfs/genfs_node.h>

struct nb_node;

/* mnt_data */
struct os_mount {
	struct mount		*mp;
	struct super_block	*sb;
	struct os_bdev		*bdev;
	bool			 nocase;	/* names differ in more */

	/*
	 * The thread that writes back what the page daemon cannot, and the
	 * faults in progress, which keep inodes in use.
	 */
	kmutex_t		 lock;
	kcondvar_t		 cv;
	TAILQ_HEAD(, nb_node)	 queue;
	struct lwp		*writer;
	bool			 pause;
	bool			 busy;
	bool			 stop;
	unsigned int		 nfaults;
};

/* v_data.  genfs wants its part to be the first. */
struct nb_node {
	struct genfs_node	 gnode;
	struct vnode		*vp;
	struct inode		*ip;
	uint64_t		 ino;		/* the key in the vnode cache */
	struct lockf		*lockf;

	unsigned int		 nwriters;	/* opened it, and not closed */

	/* v_interlock; of a write that nobody has heard of yet */
	int			 error;

	/* vmobjlock; how often dirty pages came back without being written */
	unsigned int		 returned;

	/* lock of the mount */
	TAILQ_ENTRY(nb_node)	 link;
	bool			 queued;

	/*
	 * Read when somebody first asks.  acl stays NULL if there is none.
	 * Whoever looks at it has the vnode lock, and whoever changes it has
	 * that exclusive.
	 */
	kmutex_t		 acllock;
	bool			 aclknown;
	struct acl		*acl;
};

static inline struct os_mount *
VFSTONB(struct mount *mp)
{

	return mp->mnt_data;
}

static inline struct nb_node *
VTONB(struct vnode *vp)
{

	return vp->v_data;
}

extern struct vfsops nb_vfsops;
extern const struct vnodeopv_desc nb_vnodeop_opv_desc;
extern const struct vnodeopv_desc nb_specop_opv_desc;
extern const struct vnodeopv_desc nb_fifoop_opv_desc;
extern int (**nb_vnodeop_p)(void *);
extern int (**nb_specop_p)(void *);
extern int (**nb_fifoop_p)(void *);

/* What port/ hands on. */
struct os_uio {
	struct uio	*uio;
	int		 advice;	/* to read ahead */
	int		 error;		/* uio is behind what was written */
};

/* What os/netbsd says of the vnode it gave to xport_inode_attach(). */
static inline struct vnode *
nb_vnode(struct os_vnode *vn)
{

	return (struct vnode *)vn;
}

/* nb_vfsops.c */
struct nb_node *nb_node_alloc(struct vnode *, struct inode *);
void	 nb_node_free(struct nb_node *);
voff_t	 nb_file_vsize(struct mount *, uint64_t);

/* nb_pages.c */
void	 nb_pages_init(void);
void	 nb_pages_fini(void);
extern const struct genfs_ops nb_genfsops;
int	 nb_vop_getpages(void *);
int	 nb_vop_putpages(void *);
void	 nb_pages_drop(struct vnode *);
int	 nb_writer_start(struct os_mount *);
void	 nb_writer_stop(struct os_mount *);
void	 nb_writer_pause(struct os_mount *, bool);
void	 nb_writer_forget(struct nb_node *);
void	 nb_faults_wait(struct os_mount *);

/* nb_names.c */
int	 nb_find(struct vnode *dvp, const char *name, size_t len,
	    struct vnode **);
int	 nb_vop_lookup(void *);
int	 nb_vop_create(void *);
int	 nb_vop_mknod(void *);
int	 nb_vop_mkdir(void *);
int	 nb_vop_symlink(void *);
int	 nb_vop_link(void *);
int	 nb_vop_remove(void *);
int	 nb_vop_rmdir(void *);

/* nb_rename.c */
int	 nb_vop_rename(void *);

/* nb_acl.c */
int	 nb_acl_get(struct nb_node *, struct acl **);
void	 nb_acl_forget(struct nb_node *);
int	 nb_acl_chmod(struct nb_node *, mode_t);
int	 nb_acl_inherit(struct inode *dir, mode_t *, struct acl **);
int	 nb_acl_give(struct inode *, mode_t, struct acl *);

/* os_vfs.c: who is asking, as long as it is not the thread itself. */
kauth_cred_t nb_cred_enter(kauth_cred_t);
void	 nb_cred_exit(kauth_cred_t);

/* Is it kept from being written to? */
static inline bool
nb_rdonly(const struct vnode *vp)
{

	return (vp->v_mount->mnt_flag & MNT_RDONLY) != 0;
}

#endif /* _OS_NETBSD_NB_NODE_H_ */
