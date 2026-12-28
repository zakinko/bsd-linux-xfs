/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_POSIX_ACL_H_
#define _PORT_LINUX_POSIX_ACL_H_

/*
 * CONFIG_XFS_POSIX_ACL is off.  With SB_POSIXACL never set on a mount these
 * are what Linux does too: a new file gets the mode with the umask applied by
 * the caller, and no list.
 */

#include <linux/fs.h>

struct posix_acl;

#define ACL_TYPE_ACCESS		0x8000
#define ACL_TYPE_DEFAULT	0x4000

static inline int
posix_acl_create(struct inode *dir, umode_t *mode, struct posix_acl **dacl,
    struct posix_acl **acl)
{
	*dacl = NULL;
	*acl = NULL;
	return 0;
}

#define posix_acl_release(acl)			((void)(acl))
#define posix_acl_chmod(idmap, dentry, mode)	((void)(dentry), 0)
#define cache_no_acl(ip)			((void)(ip))

#endif /* _PORT_LINUX_POSIX_ACL_H_ */
