/* Power-management ops initialisers, deliberately without an include guard: re-applied after LinuxKPI's linux/pm.h, which defines some of
 * these only under CONFIG_PM_SLEEP and not the runtime ones at all. Plain designated initialisers for struct dev_pm_ops, whatever
 * CONFIG_PM is. Nothing runs: syntax census only. */
/* Linux 7.x form: each initialiser expands to designated members with a TRAILING comma, so "= { SYSTEM_SLEEP_PM_OPS(a, b) RUNTIME_PM_OPS(c, d, e) };"
 * (sound/soc/sof/sof-acpi-dev.c) has no comma between the two. The older SET_* forms carry no extra comma of their own. */
#undef SYSTEM_SLEEP_PM_OPS
#define SYSTEM_SLEEP_PM_OPS(s, r) .suspend = s, .resume = r, .freeze = s, .thaw = r, .poweroff = s, .restore = r,
#undef SET_SYSTEM_SLEEP_PM_OPS
#define SET_SYSTEM_SLEEP_PM_OPS(s, r) SYSTEM_SLEEP_PM_OPS(s, r)
#undef RUNTIME_PM_OPS
#define RUNTIME_PM_OPS(s, r, i) .runtime_suspend = s, .runtime_resume = r, .runtime_idle = i,
#undef SET_RUNTIME_PM_OPS
#define SET_RUNTIME_PM_OPS(s, r, i) RUNTIME_PM_OPS(s, r, i)
/* the exported-ops definitions: a plain const struct definition; the export itself is a module-link matter */
#undef EXPORT_DEV_PM_OPS
#define EXPORT_DEV_PM_OPS(name) const struct dev_pm_ops name
#undef EXPORT_NS_DEV_PM_OPS
#define EXPORT_NS_DEV_PM_OPS(name, ns) const struct dev_pm_ops name
#undef EXPORT_GPL_DEV_PM_OPS
#define EXPORT_GPL_DEV_PM_OPS(name) const struct dev_pm_ops name
#undef EXPORT_NS_GPL_DEV_PM_OPS
#define EXPORT_NS_GPL_DEV_PM_OPS(name, ns) const struct dev_pm_ops name
#undef pm_ptr
#define pm_ptr(p) (p)
#undef pm_sleep_ptr
#define pm_sleep_ptr(p) (p)
/* static ops for suspend/resume only (Linux 7.x DEFINE_SIMPLE_DEV_PM_OPS) */
#undef DEFINE_SIMPLE_DEV_PM_OPS
#define DEFINE_SIMPLE_DEV_PM_OPS(name, suspend_fn, resume_fn) static const struct dev_pm_ops name = { SYSTEM_SLEEP_PM_OPS(suspend_fn, resume_fn) }
