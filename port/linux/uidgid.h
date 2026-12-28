/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_UIDGID_H_
#define _PORT_LINUX_UIDGID_H_

/*
 * User and group ids.  There is one name space for them here, so the mapping
 * to and from it is the identity.  They stay structures of their own so that
 * the compiler catches a mix-up.
 */

#include <linux/types.h>

typedef struct { uint32_t val; } kuid_t;
typedef struct { uint32_t val; } kgid_t;

struct user_namespace;

#define KUIDT_INIT(v)	((kuid_t){ (v) })
#define KGIDT_INIT(v)	((kgid_t){ (v) })
#define GLOBAL_ROOT_UID	KUIDT_INIT(0)
#define GLOBAL_ROOT_GID	KGIDT_INIT(0)

static inline bool
uid_eq(kuid_t a, kuid_t b)
{
	return a.val == b.val;
}

static inline bool
gid_eq(kgid_t a, kgid_t b)
{
	return a.val == b.val;
}

static inline bool
uid_valid(kuid_t u)
{
	return u.val != UINT32_MAX;
}

static inline bool
gid_valid(kgid_t g)
{
	return g.val != UINT32_MAX;
}

static inline kuid_t
make_kuid(struct user_namespace *ns, uint32_t uid)
{
	return KUIDT_INIT(uid);
}

static inline kgid_t
make_kgid(struct user_namespace *ns, uint32_t gid)
{
	return KGIDT_INIT(gid);
}

static inline uint32_t
from_kuid(struct user_namespace *ns, kuid_t u)
{
	return u.val;
}

static inline uint32_t
from_kgid(struct user_namespace *ns, kgid_t g)
{
	return g.val;
}

#endif /* _PORT_LINUX_UIDGID_H_ */
