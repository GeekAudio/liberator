/*
 * IO80211Controller.h
 * RTW89 for macOS
 *
 * Interface declarations for IO80211FamilyLegacy's IO80211Controller, sufficient to subclass it.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef _RTW89_LEGACY_IO80211CONTROLLER_H
#define _RTW89_LEGACY_IO80211CONTROLLER_H

#include <IOKit/network/IOEthernetController.h>
#include <net/ethernet.h>

#include "io80211_legacy_fwd.inc"

class IO80211Controller : public IOEthernetController {
	OSDeclareAbstractStructors(IO80211Controller);

public:
#include "io80211_ctrl_slots.inc"

private:

	uint8_t rtw89_recon_reserved[1048 - 280];
};

static_assert(sizeof(IO80211Controller) == 1048,
    "sizeof(IO80211Controller) must be the 0x418 macOS expects of this class");

#endif
