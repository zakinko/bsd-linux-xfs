/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_MNT_IDMAPPING_H_
#define _PORT_LINUX_MNT_IDMAPPING_H_

/*
 * Mounts that show other owners than the disk has do not exist here.  The
 * types are kept, the mapping is the identity.
 */

#include <linux/uidgid.h>

typedef struct { uint32_t val; } vfsuid_t;
typedef struct { uint32_t val; } vfsgid_t;

struct mnt_idmap {
	int	 dummy;
};

#define nop_mnt_idmap	xport_nop_mnt_idmap
extern struct mnt_idmap nop_mnt_idmap;

static inline kuid_t
vfsuid_into_kuid(vfsuid_t u)
{
	return KUIDT_INIT(u.val);
}

static inline kgid_t
vfsgid_into_kgid(vfsgid_t g)
{
	return KGIDT_INIT(g.val);
}

static inline kuid_t
from_vfsuid(const struct mnt_idmap *m, struct user_namespace *ns, vfsuid_t u)
{
	return KUIDT_INIT(u.val);
}

static inline kgid_t
from_vfsgid(const struct mnt_idmap *m, struct user_namespace *ns, vfsgid_t g)
{
	return KGIDT_INIT(g.val);
}

#endif /* _PORT_LINUX_MNT_IDMAPPING_H_ */
