/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_SYNC_H_
#define _PORT_SYNC_H_

/* Called once by the glue, before anything of xfs/ runs. */
void	xport_sync_init(void);

#endif /* _PORT_SYNC_H_ */
