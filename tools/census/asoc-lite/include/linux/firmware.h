/* ASoC-lite overlay: LinuxKPI's linux/firmware.h, then Linux 7.x's "__free(firmware)" cleanup class (include/linux/firmware.h defines it with
 * DEFINE_FREE). */
#include_next <linux/firmware.h>
#include <linux/cleanup.h>
#ifndef NMX_FIRMWARE_FREE
#define NMX_FIRMWARE_FREE
DEFINE_FREE(firmware, const struct firmware *, if (_T) release_firmware(_T))
#endif
