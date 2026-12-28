/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * A complaint about a state that should not be, with the way it came about.
 */

#ifndef _PORT_REPORT_H_
#define _PORT_REPORT_H_

void	 xport_report(const char *, ...)
	    __attribute__((__format__(__printf__, 1, 2)));

#endif /* _PORT_REPORT_H_ */
