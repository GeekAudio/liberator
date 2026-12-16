/* Kconfig values for building nouveau (Linux 6.14) through the xkpi layer, included before every nouveau source.
 * The values are Kconfig's own defaults (drivers/gpu/drm/nouveau/Kconfig); options left out here are off, and
 * nouveausrc.py must be given the same set so the sources that need them are not built. */
#ifndef NMX_NOUVEAU_CONFIG_H
#define NMX_NOUVEAU_CONFIG_H

#define CONFIG_NOUVEAU_DEBUG 5          /* maximum debug level compiled in (range 0-7, default 5) */
#define CONFIG_NOUVEAU_DEBUG_DEFAULT 3  /* default debug level (default 3) */
/* off: CONFIG_NOUVEAU_DEBUG_MMU, CONFIG_NOUVEAU_DEBUG_PUSH, CONFIG_DRM_NOUVEAU_BACKLIGHT, CONFIG_DRM_NOUVEAU_SVM,
 *      CONFIG_DEBUG_FS (also drops the CRC sources), CONFIG_LEDS_CLASS, CONFIG_ACPI, CONFIG_COMPAT,
 *      CONFIG_NOUVEAU_PLATFORM_DRIVER */

#include "nmx_nouveau_compat.h"
#endif
