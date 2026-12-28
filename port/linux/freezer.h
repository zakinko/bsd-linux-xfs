/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_FREEZER_H_
#define _PORT_LINUX_FREEZER_H_

#include <linux/sched.h>

/*
 * Linux stops the threads of a file system before it suspends the machine.
 * The systems this runs on do not ask that of us.
 */
#define set_freezable()		((void)0)
#define try_to_freeze()		((void)0)
#define freezing(t)		((void)(t), false)

#endif /* _PORT_LINUX_FREEZER_H_ */
