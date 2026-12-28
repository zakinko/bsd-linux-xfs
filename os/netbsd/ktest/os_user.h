/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Stands in for os/user/os_user.h, so that the tests in port/tests that do
 * not need a process run in the kernel as well.  See selftest_port.c.
 */

#ifndef _OS_NETBSD_KTEST_OS_USER_H_
#define _OS_NETBSD_KTEST_OS_USER_H_

unsigned long os_user_reclaim(unsigned long want);
void	 os_user_fail_allocs(unsigned int n);
size_t	 os_user_allocated(void);

#endif /* _OS_NETBSD_KTEST_OS_USER_H_ */
