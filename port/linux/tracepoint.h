/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

#ifndef _PORT_LINUX_TRACEPOINT_H_
#define _PORT_LINUX_TRACEPOINT_H_

/*
 * There is no tracing.  xfs_trace.h is compiled as it is, and each of the
 * events in it becomes a function that does nothing.  The arguments are still
 * checked against the prototype, so a call cannot rot.
 */

#define TP_PROTO(...)		__VA_ARGS__
#define TP_ARGS(...)
#define TP_STRUCT__entry(...)
#define TP_fast_assign(...)
#define TP_printk(...)

#define DECLARE_EVENT_CLASS(name, ...)					\
	struct xport_trace_class_##name

#define XPORT_TRACE_EVENT(name, proto)					\
	static inline void __attribute__((__unused__))			\
	trace_##name(proto)						\
	{								\
	}								\
	static inline bool __attribute__((__unused__))			\
	trace_##name##_enabled(void)					\
	{								\
		return false;						\
	}								\
	struct xport_trace_##name

#define DEFINE_EVENT(class, name, proto, args)				\
	XPORT_TRACE_EVENT(name, TP_PROTO(proto))
#define TRACE_EVENT(name, proto, ...)					\
	XPORT_TRACE_EVENT(name, TP_PROTO(proto))

#define TRACE_DEFINE_ENUM(e)						\
	struct xport_trace_enum

#endif /* _PORT_LINUX_TRACEPOINT_H_ */
