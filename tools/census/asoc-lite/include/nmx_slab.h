/* Linux 7.x typed allocation helpers (include/linux/slab.h): the first argument is a pointer expression or a type, the optional last one the gfp
 * flags (GFP_KERNEL when left out). Deliberately without an include guard: LinuxKPI's own slab.h defines kmalloc_obj/kmalloc_objs/kzalloc_obj(s) with
 * the flags mandatory ("too few arguments ... expected 2" on kmalloc_objs(**out, capacity)), so this is applied again after it (overlay linux/slab.h). */
#undef NMX_GFP_
#undef NMX_GFP
#define NMX_GFP_(g, ...) g
#define NMX_GFP(...) NMX_GFP_(__VA_ARGS__ __VA_OPT__(,) GFP_KERNEL, 0)
#undef kmalloc_obj
#define kmalloc_obj(P, ...)  kmalloc(sizeof(P), NMX_GFP(__VA_ARGS__))
#undef kzalloc_obj
#define kzalloc_obj(P, ...)  kzalloc(sizeof(P), NMX_GFP(__VA_ARGS__))
#undef kmalloc_objs
#define kmalloc_objs(P, N, ...) kmalloc_array((N), sizeof(P), NMX_GFP(__VA_ARGS__))
#undef kzalloc_objs
#define kzalloc_objs(P, N, ...) kcalloc((N), sizeof(P), NMX_GFP(__VA_ARGS__))
#undef kvmalloc_obj
#define kvmalloc_obj(P, ...)  kvmalloc(sizeof(P), NMX_GFP(__VA_ARGS__))
#undef kvzalloc_obj
#define kvzalloc_obj(P, ...)  kvzalloc(sizeof(P), NMX_GFP(__VA_ARGS__))
#undef kvmalloc_objs
#define kvmalloc_objs(P, N, ...) kvmalloc_array((N), sizeof(P), NMX_GFP(__VA_ARGS__))
#undef kvzalloc_objs
#define kvzalloc_objs(P, N, ...) kvcalloc((N), sizeof(P), NMX_GFP(__VA_ARGS__))

/* __free(kvfree): Linux's DEFINE_FREE(kvfree, ...) from include/linux/slab.h (LinuxKPI has kfree only) */
#include <linux/cleanup.h>
#ifndef NMX_FREE_KVFREE
#define NMX_FREE_KVFREE
DEFINE_FREE(kvfree, void *, if (!IS_ERR_OR_NULL(_T)) kvfree(_T))
#endif
