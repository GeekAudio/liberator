/* ASoC-lite overlay: LinuxKPI's request_module() loads a kernel module through kern_kldload. A kext has no module loading of its own, so the port
 * answers "no such module" and the Linux code takes its not-available path. */
#include_next <linux/kmod.h>
#undef request_module
#define request_module(...) (-ENOENT)
#undef request_module_nowait
#define request_module_nowait(...) (-ENOENT)
