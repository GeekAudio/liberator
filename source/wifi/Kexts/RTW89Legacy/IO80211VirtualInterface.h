/*
 * IO80211VirtualInterface.h
 * RTW89 for macOS
 *
 * Interface declarations for IO80211VirtualInterface and IO80211P2PInterface.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef _RTW89_LEGACY_IO80211VIRTUALINTERFACE_H
#define _RTW89_LEGACY_IO80211VIRTUALINTERFACE_H

#include <IOKit/IOService.h>
#include <net/ethernet.h>

#include "io80211_legacy_fwd.inc"

class IO80211VirtualInterface : public IOService {
	OSDeclareAbstractStructors(IO80211VirtualInterface);

public:
#include "io80211_vif_slots.inc"

private:
	uint8_t rtw89_recon_reserved[544 - 136];
};

static_assert(sizeof(IO80211VirtualInterface) == 544,
    "sizeof(IO80211VirtualInterface) must be the 0x220 macOS expects of this class");

class IO80211P2PInterface : public IO80211VirtualInterface {
	OSDeclareAbstractStructors(IO80211P2PInterface);

public:
#include "io80211_p2p_slots.inc"

};

static_assert(sizeof(IO80211P2PInterface) == 544,
    "IO80211P2PInterface adds no fields — both MetaClass ctors pass 0x220");

#endif
