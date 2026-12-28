/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * What port/os.h needs to know about NetBSD.
 *
 * This is included by every file under xfs/, together with headers that
 * define Linux names.  So it brings in as little of the kernel as it can:
 * the opaque types are storage of the right size, not kmutex_t and friends,
 * and nb_impl.h checks the sizes where the real types are known.
 */

#ifndef _OS_NETBSD_OS_DEP_H_
#define _OS_NETBSD_OS_DEP_H_

#include <sys/types.h>
#include <sys/stdint.h>
#include <sys/stdarg.h>
#include <sys/errno.h>

#include <lib/libkern/libkern.h>

/* From sys/systm.h, which would drag in half of the kernel. */
int	snprintf(char *, size_t, const char *, ...) __printflike(3, 4);
int	vsnprintf(char *, size_t, const char *, va_list) __printflike(3, 0);

/*
 * The page size is a variable for modules on some ports, but XFS sizes
 * arrays with it.  The makefile says what it is and os_mem.c checks it.
 */
#ifndef OS_PAGE_SHIFT
#error "OS_PAGE_SHIFT must come from the makefile"
#endif

typedef struct { void *volatile nb_owner; } os_spin_t;	/* a CPU */
typedef struct { uintptr_t nb_w[3]; } os_cv_t;

typedef struct {
	void	 *volatile nb_owner;	/* a thread, and NB_WAITERS */
	os_cv_t	  nb_cv;
} os_mutex_t;

typedef struct { volatile unsigned int nb_done; } os_once_t;

typedef struct {
	void	 *nb_lwp;
	void	(*nb_fn)(void *);
	void	 *nb_arg;
} os_thread_t;

/* A kernel with DDB has the names. */
#ifdef NB_DDB
#define OS_HAS_SYMBOL
#endif

#endif /* _OS_NETBSD_OS_DEP_H_ */
