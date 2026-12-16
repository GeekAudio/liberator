/*
 * lkpi_config.h
 * RTW89 for macOS
 *
 * Kernel configuration for the userspace rtw89 build, included by every translation unit.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_CONFIG_H
#define LKPI_CONFIG_H
#define CONFIG_RTW89_CORE 1
#define CONFIG_RTW89_PCI 1
#define CONFIG_RTW89_8922A 1
#define CONFIG_RTW89_8922AE 1
#define CONFIG_RTW89_DEBUG 1
#define CONFIG_RTW89_DEBUGMSG 1

#define CONFIG_64BIT 1
#define CONFIG_X86_64 1
#define CONFIG_HZ 1000
#define LKPI_USERSPACE 1

#define WANT_NET80211 1

#define __FreeBSD__ 1
#endif
