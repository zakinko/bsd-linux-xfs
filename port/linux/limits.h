/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_LIMITS_H_
#define _PORT_LINUX_LIMITS_H_

/*
 * The C library of a Linux host gets some of its limits from a header of
 * this name, and has to find that one too.
 */
#ifdef __has_include_next
#if __has_include_next(<linux/limits.h>)
#include_next <linux/limits.h>
#endif
#endif

/*
 * The compiler's own numbers, because not every kernel has <limits.h>.
 */
#undef INT_MAX
#define INT_MAX		__INT_MAX__
#undef INT_MIN
#define INT_MIN		(-INT_MAX - 1)
#undef UINT_MAX
#define UINT_MAX	(~0U)
#undef USHRT_MAX
#define USHRT_MAX	((unsigned short)~0U)
#undef LONG_MAX
#define LONG_MAX	__LONG_MAX__
#undef LONG_MIN
#define LONG_MIN	(-LONG_MAX - 1L)
#undef ULONG_MAX
#define ULONG_MAX	(~0UL)
#undef LLONG_MAX
#define LLONG_MAX	__LONG_LONG_MAX__
#undef LLONG_MIN
#define LLONG_MIN	(-LLONG_MAX - 1LL)
#undef ULLONG_MAX
#define ULLONG_MAX	(~0ULL)
#ifndef SIZE_MAX
#define SIZE_MAX	(~(size_t)0)
#endif

#undef U32_MAX
#define U32_MAX		((u32)~0U)
#undef U64_MAX
#define U64_MAX		((u64)~0ULL)
#undef S32_MAX
#define S32_MAX		((s32)(U32_MAX >> 1))
#undef S32_MIN
#define S32_MIN		((s32)(-S32_MAX - 1))
#undef S64_MAX
#define S64_MAX		((s64)(U64_MAX >> 1))
#undef S64_MIN
#define S64_MIN		((s64)(-S64_MAX - 1))

/*
 * XFS uses these for the size of its own buffers and for what it lets an
 * attribute be, so they are Linux's and not the system's.
 */
#undef PATH_MAX
#define PATH_MAX	4096
#undef NAME_MAX
#define NAME_MAX	255

#endif /* _PORT_LINUX_LIMITS_H_ */
