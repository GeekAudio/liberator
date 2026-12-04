/*
 * ieee80211.h
 * RTW89 for macOS
 *
 * Wrapper around the FreeBSD net80211 header. That header defines WME_AC_BE / BK / VI / VO and WME_NUM_AC as object-like macros;
 * the ath11k / ath12k drivers declare `enum wme_ac { WME_AC_BE, ... }` with the same names. The macros are removed right after the
 * header is read; nothing in the Wi-Fi drivers uses the FreeBSD values.
 *
 * Written for this port from the public API; no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include_next <net80211/ieee80211.h>
#ifndef NMX_WME_UNDEF
#define NMX_WME_UNDEF
#undef WME_AC_BE
#undef WME_AC_BK
#undef WME_AC_VI
#undef WME_AC_VO
#undef WME_NUM_AC
#endif
