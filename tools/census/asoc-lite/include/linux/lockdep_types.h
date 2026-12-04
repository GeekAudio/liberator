/* ASoC-lite overlay: Linux 7.x include/linux/soundwire/sdw.h includes <linux/lockdep_types.h> for "struct lock_class_key" (a by-value member of
 * struct sdw_bus). LinuxKPI has no such header; its linux/lockdep.h has the type. An empty stub would leave the member's type incomplete. */
#include <linux/lockdep.h>
