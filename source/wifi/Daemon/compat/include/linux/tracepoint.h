/*
 * tracepoint.h
 * RTW89 for macOS
 *
 * Tracepoints compile to nothing: each TRACE_EVENT / DEFINE_EVENT becomes an empty inline trace_<name>() taking the declared
 * parameters, so the driver's trace_*() calls are still type-checked. Only the parameter list is kept; the record layout and
 * format string are dropped.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <lkpi/lkpi.h>

#ifndef LKPI_TRACEPOINT_H
#define LKPI_TRACEPOINT_H
#define TP_PROTO(args...) (args)
#define TP_ARGS(args...) args
#define TP_STRUCT__entry(args...)
#define TP_fast_assign(args...)
#define TP_printk(fmt, args...)
#define __field(type, item)
#define __array(type, item, len)
#define __string(item, src)
#define __dynamic_array(type, item, len)
#define TRACE_EVENT(name, proto, args, ...) static inline void trace_##name proto { }
#define DECLARE_EVENT_CLASS(name, proto, args, ...)
#define EXPORT_TRACEPOINT_SYMBOL_GPL(name) _Static_assert(1, "tracepoint export is a no-op")
#define EXPORT_TRACEPOINT_SYMBOL(name) _Static_assert(1, "tracepoint export is a no-op")
#define DEFINE_EVENT(template, name, proto, args) static inline void trace_##name proto { }
#endif
