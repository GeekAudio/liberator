/* ASoC-lite overlay: the end of every trace header ("#include <trace/define_trace.h>") normally re-reads the header to generate the
 * tracepoint code. The overlay's linux/tracepoint.h already turned each TRACE_EVENT into an empty inline, so there is nothing to generate. */
#undef CREATE_TRACE_POINTS
