/*
 * cfg80211.h
 * RTW89 for macOS
 *
 * Wrapper around the FreeBSD LinuxKPI <net/cfg80211.h> in compat/vendor.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_WRAP_NET_CFG80211_H
#define LKPI_WRAP_NET_CFG80211_H
#include_next <net/cfg80211.h>
#include <lkpi/fix_cfg80211.h>
#endif
