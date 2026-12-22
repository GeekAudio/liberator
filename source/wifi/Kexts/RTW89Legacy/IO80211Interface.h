/*
 * IO80211Interface.h
 * RTW89 for macOS
 *
 * Interface declarations for IO80211FamilyLegacy's IO80211Interface.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef _RTW89_LEGACY_IO80211INTERFACE_H
#define _RTW89_LEGACY_IO80211INTERFACE_H

#include <IOKit/network/IOEthernetInterface.h>
#include <net/ethernet.h>

#include "io80211_legacy_fwd.inc"

class IO80211Interface : public IOEthernetInterface {
	OSDeclareAbstractStructors(IO80211Interface);

public:
#include "io80211_iface_slots.inc"

	void postMessage(unsigned int msg, void *data = NULL, unsigned long len = 0);

private:
	uint8_t rtw89_recon_reserved[832 - 328];
};

static_assert(sizeof(IO80211Interface) == 832,
    "sizeof(IO80211Interface) must be the 0x340 macOS expects of this class");

#endif
