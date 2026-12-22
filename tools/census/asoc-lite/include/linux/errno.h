/* ASoC-lite overlay: LinuxKPI's errno.h, then Linux's own ENOTSUPP (524). LinuxKPI aliases it to EOPNOTSUPP, so "case -ENOTSUPP: case -EOPNOTSUPP:"
 * (sound/soc/soc-utils.c) is a duplicate case value there and not in Linux. */
#include_next <linux/errno.h>
#undef ENOTSUPP
#define ENOTSUPP 524
