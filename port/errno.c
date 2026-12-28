/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#include <linux/errno.h>

int
xport_errno_out(int error)
{
	switch (error < 0 ? -error : error) {
	case EFSCORRUPTED:
	case EFSBADCRC:
		return EIO;
	case ENODATA:
		return XPORT_OS_ENOATTR;
	case ENOTBLK:
	case ENOLINK:
	case ENOSR:
		return EIO;
	default:
		return error < 0 ? -error : error;
	}
}
