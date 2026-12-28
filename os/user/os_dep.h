/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Userland, for tests: threads are POSIX threads, and "completion context" is
 * the threads of os_block.c.  What a kernel would not allow is a panic here:
 * to sleep with a spin lock held or in completion context, or to release a
 * mutex that is another thread's.
 */

#ifndef _OS_USER_OS_DEP_H_
#define _OS_USER_OS_DEP_H_

#include <sys/types.h>

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define OS_PAGE_SHIFT	12

typedef struct {
	pthread_mutex_t	 lock;
	const void	*owner;
} os_mutex_t;

typedef os_mutex_t	os_spin_t;
typedef pthread_cond_t	os_cv_t;
typedef pthread_t	os_thread_t;
typedef pthread_once_t	os_once_t;

#endif /* _OS_USER_OS_DEP_H_ */
