/* ASoC-lite overlay: LinuxKPI's completion.h defines complete(c) as a function-like macro, which also rewrites a call through a struct member named
 * "complete" (sound/soc/soc-topology.c: tplg->ops->complete(tplg->comp) became ops->linux_complete_common(comp), a member that does not exist).
 * complete() becomes a real inline function; the member call is then left alone. Guarded: the wrapper is reached again through other headers. */
#ifndef NMX_LINUX_COMPLETION_H
#define NMX_LINUX_COMPLETION_H
#include_next <linux/completion.h>
#undef complete
static inline void complete(struct completion *c) { linux_complete_common(c, 0); }
#ifndef DECLARE_COMPLETION_ONSTACK
#define DECLARE_COMPLETION_ONSTACK(name) DECLARE_COMPLETION(name)
#endif
#endif
