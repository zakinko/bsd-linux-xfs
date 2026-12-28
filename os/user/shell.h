/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _OS_USER_SHELL_H_
#define _OS_USER_SHELL_H_

#include "tool.h"

/* Do what the standard input asks for, until it ends. */
void	 shell_run(struct tool *);

#endif /* _OS_USER_SHELL_H_ */
