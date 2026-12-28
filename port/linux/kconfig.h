/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_KCONFIG_H_
#define _PORT_LINUX_KCONFIG_H_

/*
 * IS_ENABLED(CONFIG_X) is 1 if CONFIG_X is defined to 1 and 0 if it is not
 * defined, and can be used in #if as well as in an expression.
 *
 * A defined option turns xport_cfg_ into xport_cfg_1, which brings a comma,
 * so that the 1 becomes the second argument instead of the 0.
 */
#define xport_cfg_1			0,
#define xport_cfg_second(a, b, ...)	b
#define xport_cfg_pick(x)		xport_cfg_second(x 1, 0, 0)
#define xport_cfg_paste(v)		xport_cfg_pick(xport_cfg_##v)
#define xport_cfg_value(v)		xport_cfg_paste(v)

#undef IS_ENABLED
#define IS_ENABLED(opt)			xport_cfg_value(opt)

#endif /* _PORT_LINUX_KCONFIG_H_ */
