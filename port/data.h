/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_DATA_H_
#define _PORT_DATA_H_

/*
 * Called once each by the glue: init before anything of xfs/ runs, fini when
 * nothing of it does and before the last os_rcu_barrier.
 */
void	xport_data_init(void);
void	xport_data_fini(void);

#endif /* _PORT_DATA_H_ */
