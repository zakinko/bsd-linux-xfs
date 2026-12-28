/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _OS_NETBSD_SELFTEST_MOUNT_H_
#define _OS_NETBSD_SELFTEST_MOUNT_H_

/* Mount the device, read all of it, and unmount. */
int	 nb_st_mount(const char *device);

#endif /* _OS_NETBSD_SELFTEST_MOUNT_H_ */
