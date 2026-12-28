/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_ASM_PAGE_H_
#define _PORT_ASM_PAGE_H_

#include "os.h"

/*
 * Constants, even where the system finds out its page size when it boots.
 */
#undef PAGE_SHIFT
#define PAGE_SHIFT	OS_PAGE_SHIFT
#undef PAGE_SIZE
#define PAGE_SIZE	(1UL << PAGE_SHIFT)
#undef PAGE_MASK
#define PAGE_MASK	(~(PAGE_SIZE - 1))

#endif /* _PORT_ASM_PAGE_H_ */
