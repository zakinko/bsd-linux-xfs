/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_DAX_H_
#define _PORT_LINUX_DAX_H_

/* Memory that is storage is not supported; there is never a dax device. */

struct dax_device;
struct dax_holder_operations;

#define fs_dax_get_by_bdev(bdev, off, holder, ops)	((void)(ops), (struct dax_device *)NULL)
#define fs_put_dax(dax, holder)				((void)(dax))

#define dax_break_layout_inode(ip, wait)		((void)(ip), (void)(wait), 0)
#define dax_break_layout(ip, first, last, wait)	((void)(ip), 0)
#define dax_break_layout_final(ip)		((void)(ip))
#define dax_iomap_rw(iocb, iter, next)						\
	((void)(iocb), (void)(iter), (ssize_t)-EOPNOTSUPP)
#define dax_iomap_fault(vmf, order, pfnp, errp, next)				\
	((void)(vmf), (void)(order), (void)(pfnp), VM_FAULT_SIGBUS)
#define dax_finish_sync_fault(vmf, order, pfn)					\
	((void)(vmf), (void)(pfn), VM_FAULT_SIGBUS)
#define dax_writeback_mapping_range(m, dax, wbc)				\
	((void)(m), (void)(dax), (void)(wbc), -EOPNOTSUPP)
#define daxdev_mapping_supported(desc, ip, dax)					\
	((void)(desc), (void)(ip), (void)(dax), true)
#define dax_file_unshare(ip, pos, len, next)	((void)(ip), -EOPNOTSUPP)
#define dax_remap_file_range_prep(in, pos_in, out, pos_out, len, flags, next) \
	((void)(in), -EOPNOTSUPP)

#endif /* _PORT_LINUX_DAX_H_ */
