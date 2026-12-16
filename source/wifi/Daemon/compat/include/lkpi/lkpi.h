/*
 * lkpi.h
 * RTW89 for macOS
 *
 * The whole compat surface in one include.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_LKPI_H
#define LKPI_LKPI_H
#include <lkpi/types.h>
#include <lkpi/errno.h>
#include <lkpi/bits.h>
#include <lkpi/list.h>
#include <lkpi/sync.h>
#include <lkpi/time.h>
#include <lkpi/mem.h>
#include <lkpi/printk.h>
#include <lkpi/skb.h>
#include <lkpi/device.h>
#include <lkpi/pci.h>
#include <lkpi/misc.h>
#include <lkpi/bsd.h>
#include <lkpi/net.h>
#include <lkpi/tasklet.h>
#include <lkpi/idr.h>
#include <lkpi/usb.h>
#include <lkpi/page.h>
#include <lkpi/debugfs.h>
#include <lkpi/seq_file.h>
#include <lkpi/ctype.h>
#include <lkpi/task.h>

#include <net/ieee80211_radiotap.h>

#define IEEE80211_RADIOTAP_HE_DATA1_FORMAT_MASK 0x0003

#include <net80211/ieee80211.h>
#include <net80211/_ieee80211.h>
#include <net80211/ieee80211_crypto.h>
#endif
