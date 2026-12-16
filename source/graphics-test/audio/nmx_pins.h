/*
 * Per-board pin configurations for NMXAudio, keyed by codec id and the layout-id the board already carries.
 *
 * With AppleHDA gone, nothing on macOS 26 reads a layout-id. The table (nmx_pin_table.inc) holds the pin default
 * configurations AppleALC ships for each layout; FreeBSD's hdaa asks the resource lookup for "cad<codec>.nid<nid>.config"
 * while it parses a codec, and answers from here. No layout-id, or a layout the table lacks, leaves hdaa's generic
 * behaviour untouched.
 */
#ifndef NMX_PINS_H
#define NMX_PINS_H
#include <stdint.h>

/* C functions, also called from the C++ kext source: without this the C++ side asks the linker for mangled names that
   nothing defines, the kext still links as a bundle, and the kernel refuses it when the collection is built. */
#ifdef __cplusplus
extern "C" {
#endif

/* the layout of the controller whose codecs are being attached; 0 = none. Attaches run one controller at a time. */
void nmx_pins_set_layout(uint32_t layout);
/* 1 and the configuration when the table has a pin for this codec, layout and node */
int nmx_pins_lookup(uint32_t codec, uint32_t layout, uint32_t nid, uint32_t *config);
/* hdaa's resource lookup: key "cad<codec>.nid<nid>.config", answer "0x<8 hex digits>"; 0 on a hit, else nonzero */
int nmx_pins_resource(const char *key, const char **result);
#ifdef __cplusplus
}
#endif
#endif
