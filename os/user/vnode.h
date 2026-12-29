/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * The files of a mount as a system has them: an object for each file in use,
 * and pages of data.  It is the plainest thing that does all os_vfs.h asks
 * for, and serves to test XFS and as an example.
 *
 * One lock and one condition variable are for everything.  A page is found by
 * its place in a list.  Pages are as large as the blocks of the file system
 * if those are larger than what the machine has.
 */

#ifndef _OS_USER_VNODE_H_
#define _OS_USER_VNODE_H_

#include "xport.h"

/*
 * busy		one thread fills or changes it, or throws it away
 * writing	it is on its way to the disk; it can be read, and nothing else
 * mapped	a process may write to it without asking; it is dirty as well
 */
struct page {
	struct os_vnode	*vn;
	int64_t		 pos;
	struct page	*next;		/* in the file, by pos */
	struct page	*prev;
	struct page	*older;		/* of all pages, by last use */
	struct page	*newer;
	bool		 busy;
	bool		 valid;
	bool		 dirty;
	bool		 writing;
	bool		 mapped;
	char		*data;
	struct xport_wb	 wb;
};

/* The object holds a reference to the inode. */
struct os_vnode {
	struct os_vnode	*next;		/* of the mount */
	struct os_mount	*mnt;
	struct inode	*ip;
	unsigned int	 refs;
	bool		 dying;
	bool		 flush;		/* the flusher should have a look */
	int		 error;		/* of a write nobody has heard of */
	struct page	*first;
	struct page	*last;
};

struct os_mount {
	os_spin_t	 lock;
	os_cv_t		 cv;
	struct os_vnode	*vnodes;
	unsigned int	 nunused;
	unsigned int	 maxunused;	/* files to keep that nobody uses */
	size_t		 pagesize;
	struct page	*oldest;
	struct page	*newest;
	unsigned int	 npages;
	unsigned int	 maxpages;	/* the pager frees some if more */
	bool		 stop;
	bool		 kick;		/* there is something for the flusher */
	bool		 running;
	os_thread_t	 flusher;
	os_thread_t	 pager;
	unsigned long	 pager_wrote;	/* pages written by the pager itself */
	unsigned long	 pager_left;	/* and left to the flusher */
};

/*
 * A mount can be used without mnt_start as long as nothing is written.
 * mnt_stop writes back and throws away all there is; nobody may use a file any
 * more.
 */
void	 mnt_init(struct os_mount *);
void	 mnt_start(struct os_mount *, struct super_block *);
void	 mnt_stop(struct os_mount *);

/* vn_get takes over the caller's reference to the inode. */
int	 vn_get(struct os_mount *, struct inode *, struct os_vnode **);
void	 vn_ref(struct os_vnode *);
void	 vn_put(struct os_vnode *);
int	 vn_root(struct os_mount *, struct super_block *, struct os_vnode **);
int	 vn_lookup(struct os_vnode *dir, const char *name, size_t len,
	    struct os_vnode **);

/* Write to a mapping of the file. */
int	 vn_store(struct os_vnode *, int64_t pos, const char *, size_t len);

/*
 * A place in the file that has space reserved and no data in memory for it, or
 * -1.  There must be none between operations.
 */
int64_t	 vn_unbacked(struct os_vnode *);

/* Forget all files that nobody uses, and their data with them. */
void	 mnt_forget(struct os_mount *);

/* Memory a program wants to have read or written; left is what is there. */
struct os_uio {
	char		*base;
	size_t		 left;
};

/* cache.c, for vnode.c */
void	 cache_flusher(void *);
void	 cache_pager(void *);

#endif /* _OS_USER_VNODE_H_ */
