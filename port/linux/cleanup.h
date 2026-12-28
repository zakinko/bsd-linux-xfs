/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_CLEANUP_H_
#define _PORT_LINUX_CLEANUP_H_

#include <linux/types.h>

/*
 * Things that undo themselves when the variable that holds them goes out of
 * scope.  In the expressions given to DEFINE_*, _T is the value.
 */

#undef __cleanup
#define __cleanup(fn)	__attribute__((__cleanup__(fn)))

/* type var __free(name) = value; */
#undef DEFINE_FREE
#define DEFINE_FREE(name, type, undo)					\
static inline void							\
xport_free_##name(void *xport_p)					\
{									\
	type _T = *(type *)xport_p;					\
									\
	undo;								\
}
#undef __free
#define __free(name)	__cleanup(xport_free_##name)

/* CLASS(name, var)(arguments of make); */
#undef DEFINE_CLASS
#define DEFINE_CLASS(name, type, undo, make, args...)			\
typedef type class_##name##_t;						\
static inline void							\
class_##name##_destructor(type *xport_p)				\
{									\
	type _T = *xport_p;						\
									\
	undo;								\
}									\
static inline type							\
class_##name##_constructor(args)					\
{									\
	type xport_made = make;						\
									\
	return xport_made;						\
}
#undef CLASS
#define CLASS(name, var)						\
	class_##name##_t var __cleanup(class_##name##_destructor) =	\
	    class_##name##_constructor

/* guard(name)(what to lock); */
#undef DEFINE_GUARD
#define DEFINE_GUARD(name, type, lock, unlock)				\
DEFINE_CLASS(name, type, unlock, ({ lock; _T; }), type _T)
#undef guard
#define guard(name)	xport_guard(name, __COUNTER__)
#define xport_guard(name, n)	xport_guard2(name, n)
#define xport_guard2(name, n)						\
	CLASS(name, xport_guard_##n __maybe_unused)

#endif /* _PORT_LINUX_CLEANUP_H_ */
