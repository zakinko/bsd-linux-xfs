/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Only the constants.  The rest of the interface belongs to the glue.
 */

#ifndef _PORT_LINUX_XATTR_H_
#define _PORT_LINUX_XATTR_H_

/*
 * Names and limits of extended attributes, as Linux has them.  They are part
 * of the on-disk format in effect: the prefix is not stored, but chooses the
 * namespace that is.
 */
#undef XATTR_CREATE
#define XATTR_CREATE	0x1	/* fail if it exists */
#undef XATTR_REPLACE
#define XATTR_REPLACE	0x2	/* fail if it does not */

#undef XATTR_NAME_MAX
#define XATTR_NAME_MAX	255
#undef XATTR_SIZE_MAX
#define XATTR_SIZE_MAX	65536
#undef XATTR_LIST_MAX
#define XATTR_LIST_MAX	65536

#define XATTR_SECURITY_PREFIX		"security."
#define XATTR_SECURITY_PREFIX_LEN	(sizeof(XATTR_SECURITY_PREFIX) - 1)
#define XATTR_SYSTEM_PREFIX		"system."
#define XATTR_SYSTEM_PREFIX_LEN		(sizeof(XATTR_SYSTEM_PREFIX) - 1)
#define XATTR_TRUSTED_PREFIX		"trusted."
#define XATTR_TRUSTED_PREFIX_LEN	(sizeof(XATTR_TRUSTED_PREFIX) - 1)
#define XATTR_USER_PREFIX		"user."
#define XATTR_USER_PREFIX_LEN		(sizeof(XATTR_USER_PREFIX) - 1)

#define XATTR_POSIX_ACL_ACCESS							\
	XATTR_SYSTEM_PREFIX "posix_acl_access"
#define XATTR_POSIX_ACL_DEFAULT							\
	XATTR_SYSTEM_PREFIX "posix_acl_default"

#endif /* _PORT_LINUX_XATTR_H_ */
