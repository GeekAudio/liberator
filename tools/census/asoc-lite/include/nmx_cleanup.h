/* Scope-based cleanup (Linux include/linux/cleanup.h) pieces LinuxKPI lacks. Deliberately without an include guard, like nmx_pm.h: it is applied
 * again after LinuxKPI's linux/cleanup.h (the overlay wrapper) and from the post header, because FreeBSD's <sys/kobj.h> also has a DEFINE_CLASS (a
 * different one: kobj classes) and LinuxKPI renames its own to LINUXKPI_DEFINE_CLASS. The Linux meaning wins here: DEFINE_CLASS(name, type, exit, init,
 * init_args...) defines class_<name>_t, a constructor taking init_args and a destructor run with _T = the value; CLASS(name, var)(args) declares a
 * variable with that destructor as its cleanup. Syntax census only; written from the semantics, not copied. */
#undef DEFINE_CLASS
#define DEFINE_CLASS(_name, _type, _exit, _init, _init_args...)		\
	typedef _type class_##_name##_t;				\
	static inline void class_##_name##_destructor(_type *p)	\
	{ _type _T = *p; _exit; }					\
	static inline _type class_##_name##_constructor(_init_args)	\
	{ _type t = _init; return t; }
#undef CLASS
#define CLASS(_name, var) class_##_name##_t var __attribute__((__cleanup__(class_##_name##_destructor))) = class_##_name##_constructor
#undef EXTEND_CLASS
#define EXTEND_CLASS(_name, ext, _init, _init_args...)			\
	typedef class_##_name##_t class_##_name##ext##_t;		\
	static inline void class_##_name##ext##_destructor(class_##_name##_t *p) { class_##_name##_destructor(p); } \
	static inline class_##_name##_t class_##_name##ext##_constructor(_init_args) { class_##_name##_t t = _init; return t; }
#ifndef no_free_ptr
#define __nmx_get_and_null(p, nullvalue) ({ __auto_type __ptr = &(p); __auto_type __val = *__ptr; *__ptr = nullvalue; __val; })
#define no_free_ptr(p) ((__typeof__(p)) __nmx_get_and_null(p, 0))
#define return_ptr(p) return no_free_ptr(p)
#define retain_and_null_ptr(p) ((void)__nmx_get_and_null(p, 0))
#endif

/* guard() and scoped_guard() on LinuxKPI's cleanup_<name>_t/_create/_destroy classes. LinuxKPI builds the variable and label names by pasting an
 * unexpanded __COUNTER__ ("guard_mutex___COUNTER__", "___label___COUNTER__"), so a second use in one function redeclares them; here the counter is
 * expanded first (the extra macro level) and a scoped_guard is two nested one-shot for loops, so break/return/goto leave through the destructor. */
#undef NMX_CAT_
#define NMX_CAT_(a, b) a ## b
#undef NMX_CAT
#define NMX_CAT(a, b) NMX_CAT_(a, b)
#undef guard
#define guard(_n) NMX_GUARD(_n, __COUNTER__)
#undef NMX_GUARD
#define NMX_GUARD(_n, _id) CLEANUP_NAME(_n, _t) NMX_CAT(__nmx_guard_, _id) __attribute__((__cleanup__(CLEANUP_NAME(_n, _destroy)))) = CLEANUP_NAME(_n, _create)
#undef scoped_guard
#define scoped_guard(_n, ...) NMX_SCOPED(_n, __COUNTER__, __VA_ARGS__)
#undef NMX_SCOPED
#define NMX_SCOPED(_n, _id, ...) \
	for (int NMX_CAT(__nmx_once_, _id) = 1; NMX_CAT(__nmx_once_, _id); NMX_CAT(__nmx_once_, _id) = 0) \
		for (CLEANUP_NAME(_n, _t) NMX_CAT(__nmx_sg_, _id) __attribute__((__cleanup__(CLEANUP_NAME(_n, _destroy)))) = CLEANUP_NAME(_n, _create)(__VA_ARGS__); \
		     NMX_CAT(__nmx_once_, _id); NMX_CAT(__nmx_once_, _id) = 0)
