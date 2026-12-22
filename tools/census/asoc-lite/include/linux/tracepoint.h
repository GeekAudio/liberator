/* ASoC-lite overlay: tracepoints as empty inlines, so the real include/trace/events/*.h headers (sof.h, sof_intel.h ...) declare every
 * trace_<event>() and trace_<event>_enabled() the sources call, with the argument types checked, and nothing is recorded.
 * Deliberately without an include guard against the trace headers' own multi-read scheme: they are read once here. */
#ifndef NMX_TRACEPOINT_H
#define NMX_TRACEPOINT_H
#define TP_PROTO(args...) (args)
#define TP_ARGS(args...) args
#define TP_CONDITION(args...) args
#define TP_STRUCT__entry(args...)
#define TP_fast_assign(args...)
#define TP_printk(fmt, args...)
/* No __field/__entry/__get_str helpers on purpose: they only appear inside the arguments of TP_STRUCT__entry, TP_fast_assign and TP_printk,
 * which expand to nothing, so those arguments are never expanded. Defining them globally would break unrelated code (LinuxKPI's
 * rbtree.h has a member named __entry). */
#define TRACE_EVENT(name, proto, args, ...) \
	static inline void trace_##name proto { } \
	static inline bool trace_##name##_enabled(void) { return false; }
#define TRACE_EVENT_CONDITION(name, proto, args, cond, ...) TRACE_EVENT(name, proto, args)
#define DECLARE_EVENT_CLASS(name, proto, args, ...)
#define DEFINE_EVENT(template, name, proto, args) \
	static inline void trace_##name proto { } \
	static inline bool trace_##name##_enabled(void) { return false; }
#define DEFINE_EVENT_PRINT(template, name, proto, args, print) DEFINE_EVENT(template, name, proto, args)
#define EXPORT_TRACEPOINT_SYMBOL_GPL(name) _Static_assert(1, "tracepoint export is a no-op")
#define EXPORT_TRACEPOINT_SYMBOL(name) _Static_assert(1, "tracepoint export is a no-op")
#endif
