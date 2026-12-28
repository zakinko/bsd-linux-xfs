/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * A very small system for the tests of the data structures.  Unlike os/user
 * it can be told to run out of memory, keeps what was logged, and complains
 * when something sleeps where it must not.
 */

#ifndef _TESTS_DATA_OS_DEP_H_
#define _TESTS_DATA_OS_DEP_H_

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#define OS_PAGE_SHIFT	12

typedef pthread_mutex_t	os_mutex_t;
typedef pthread_mutex_t	os_spin_t;
typedef pthread_cond_t	os_cv_t;
typedef pthread_t	os_thread_t;
typedef pthread_once_t	os_once_t;

#endif /* _TESTS_DATA_OS_DEP_H_ */
