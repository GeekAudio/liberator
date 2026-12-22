/*
 * SPDX-License-Identifier: MIT
 *
 * The boot argument nmxi915_guc=<n> sets i915's enable_guc for this machine. i915 (6.14) returns -EIO from its micro-
 * controller bring-up ("Enabling uc failed (-5)", GT wedged) whenever GuC loading fails, whatever the cause: a missing or
 * rejected GuC image, a failed handshake, or a WOPCM that firmware already locked while GuC is switched off. HuC never
 * fails that step: on Meteor Lake and later it is loaded and authenticated by the GSC afterwards, and the GSC proxy it
 * needs is optional ("if we fail to init proxy we still want to load GSC for PM"). So the one knob that matters is how
 * much of GuC to use.
 *
 *   unset or -1  i915's own choice for the platform (the default)
 *   0            no GuC (older platforms only; Meteor Lake and later need it)
 *   1            GuC submission, HuC not loaded (media decode loses hardware assist; nothing else changes)
 *   2            HuC only
 *   3            GuC submission and HuC
 * Anything else is ignored. Plain C: the decision is tested on the host (tools/test_guc_option.py).
 */
#ifndef NMX_GUC_OPTION_H
#define NMX_GUC_OPTION_H

/* returns the value to put in enable_guc, or -2 when the argument is absent or not one of the above (leave i915's) */
static inline int nmx_guc_option(int present, int value)
{
	if (!present)
		return -2;
	if (value >= -1 && value <= 3)
		return value;
	return -2;
}

/* whether the choice leaves GuC submission off, which Meteor Lake and later (graphics version 12.70 and up) cannot run */
static inline int nmx_guc_option_breaks_platform(int value, int graphics_ver_x100)
{
	return graphics_ver_x100 >= 1270 && (value == 0 || value == 2);
}
#endif
