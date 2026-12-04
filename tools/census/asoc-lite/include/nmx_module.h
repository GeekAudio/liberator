/* Module-system macros, deliberately without an include guard: it is included again after LinuxKPI's linux/module.h and linux/export.h
 * so these definitions are the ones in force. Linux 6.14 passes the symbol namespace as a string literal
 * (EXPORT_SYMBOL_NS(sym, "NAME")), which LinuxKPI has no definition for. Nothing is exported or registered: syntax census only. */
#undef EXPORT_SYMBOL_NS
#define EXPORT_SYMBOL_NS(sym, ns)
#undef EXPORT_SYMBOL_NS_GPL
#define EXPORT_SYMBOL_NS_GPL(sym, ns)
#undef MODULE_IMPORT_NS
#define MODULE_IMPORT_NS(ns)
/* the id-table export takes a bus name as a bare word: auxiliary, acpi, of, pci, platform ... */
/* alias, soft-dependency and similar module metadata: nothing to record. Written as a static assert so the trailing ";" is a declaration. */
#undef MODULE_ALIAS
#define MODULE_ALIAS(a) _Static_assert(1, "module alias")
#undef MODULE_SOFTDEP
#define MODULE_SOFTDEP(d) _Static_assert(1, "module softdep")
#undef MODULE_DEVICE_TABLE
#define MODULE_DEVICE_TABLE(bus, table)
/* registration stubs: the init and exit functions exist and call the register calls, so the driver's struct and the calls are checked,
 * but nothing runs them */
#undef module_platform_driver
#define module_platform_driver(drv) \
	static int __attribute__((unused)) nmx_modinit_##drv(void) { return platform_driver_register(&(drv)); } \
	static void __attribute__((unused)) nmx_modexit_##drv(void) { platform_driver_unregister(&(drv)); }
#undef module_auxiliary_driver
#define module_auxiliary_driver(drv) \
	static int __attribute__((unused)) nmx_modinit_##drv(void) { return auxiliary_driver_register(&(drv)); } \
	static void __attribute__((unused)) nmx_modexit_##drv(void) { auxiliary_driver_unregister(&(drv)); }

/* Module parameters. LinuxKPI turns module_param into a SYSCTL_* declaration per type (bool, int, charp ...); the sysctl machinery means
 * nothing in a syntax census, and the charp form does not survive it. The variable must still exist and be addressable, so each use
 * takes its address into an unused constant: a misspelt or undeclared parameter variable is still an error. */
#define NMX_CAT2(a, b) a##b
#define NMX_CAT(a, b) NMX_CAT2(a, b)
#undef module_param
#define module_param(var, type, perm) static const void *const NMX_CAT(nmx_param_, __COUNTER__) __attribute__((unused)) = (const void *)&(var)
#undef module_param_named
#define module_param_named(name, var, type, perm) module_param(var, type, perm)
#undef module_param_unsafe
#define module_param_unsafe(var, type, perm) module_param(var, type, perm)
#undef module_param_named_unsafe
#define module_param_named_unsafe(name, var, type, perm) module_param(var, type, perm)
#undef module_param_string
#define module_param_string(name, str, len, perm) module_param(str, string, perm)
#undef module_param_array
#define module_param_array(var, type, addr_argc, mode) module_param(var, type, mode)
#undef MODULE_PARM_DESC
#define MODULE_PARM_DESC(name, desc) _Static_assert(1, "param description")

#undef MODULE_ALIAS_CHARDEV_MAJOR
#define MODULE_ALIAS_CHARDEV_MAJOR(major)
