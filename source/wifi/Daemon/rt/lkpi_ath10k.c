/*
 * lkpi_ath10k.c
 * RTW89 for macOS
 *
 * What the Qualcomm ath10k PCIe driver calls that the RTW89 driver never did. Sixteen entry points, each a thin
 * answer for a Mac: a PCIe card on a Mac has no device tree, no NVMEM cell, no platform MAC address, no SMBIOS walk
 * the driver needs and no PM QoS list, so those report "not present" the way Linux does without the matching
 * CONFIG option. The mac80211 and cfg80211 names reach the same hardware state the existing wrappers use
 * (lkpi_hw.queue_stopped). Kept in a file of its own so no existing object changes.
 *
 * Written for this port from the public API (names, argument order, return values); no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "mac80211/lkpi_80211.h"
#include <linux/dmi.h>

/* ---- device tree, NVMEM, platform MAC address: not present on a PCIe card in a Mac ---- */

struct device_node;
struct nvmem_cell;

int of_property_read_u8(const struct device_node *np, const char *propname, u8 *out_value)
{
	(void)np; (void)propname; (void)out_value;
	return -ENOENT;
}

int of_property_read_u8_array(const struct device_node *np, const char *propname, u8 *out_values, size_t sz)
{
	(void)np; (void)propname; (void)out_values; (void)sz;
	return -ENOENT;
}

int of_property_read_string(const struct device_node *np, const char *propname, const char **out_string)
{
	(void)np; (void)propname;
	if (out_string != NULL)
		*out_string = NULL;
	return -ENOENT;
}

int of_property_read_string_index(const struct device_node *np, const char *propname, int index, const char **output)
{
	(void)np; (void)propname; (void)index;
	if (output != NULL)
		*output = NULL;
	return -ENOENT;
}

/* An error pointer, not NULL: callers test IS_ERR() and treat -ENOENT as "no calibration cell, use the file". */
struct nvmem_cell *devm_nvmem_cell_get(struct device *dev, const char *id)
{
	(void)dev; (void)id;
	return ERR_PTR(-ENOENT);
}

int device_get_mac_address(struct device *dev, char *addr)
{
	(void)dev; (void)addr;
	return -ENOENT;
}

/* ---- SMBIOS: the ath10k board-name quirk table only matters on boards that carry one; none is read here ---- */

int dmi_walk(void (*decode)(const struct dmi_header *, void *), void *private_data)
{
	(void)decode; (void)private_data;
	return -ENODEV;
}

/* ---- PM QoS: a latency request is a hint to the scheduler; the daemon has no such list, so it is accepted and dropped ---- */

struct pm_qos_request;

void cpu_latency_qos_add_request(struct pm_qos_request *req, s32 value)
{
	(void)req; (void)value;
}

void cpu_latency_qos_remove_request(struct pm_qos_request *req)
{
	(void)req;
}

/* ---- crc32_le: reflected CRC-32 (polynomial 0xEDB88320), no initial or final inversion, as the kernel's crc32_le ---- */

u32 crc32_le(u32 crc, const void *p, size_t len)
{
	const u8 *b = p;
	int bit;

	while (len--) {
		crc ^= *b++;
		for (bit = 0; bit < 8; bit++)
			crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0);
	}
	return crc;
}

/* ---- skb_realloc_headroom: a copy of the frame with at least `headroom` bytes in front; the original is untouched ---- */

struct sk_buff *skb_realloc_headroom(struct sk_buff *skb, unsigned int headroom)
{
	unsigned int have = skb_headroom(skb);

	return skb_copy_expand(skb, headroom > have ? headroom : have, 0, GFP_ATOMIC);
}

/* ---- mac80211 / cfg80211 ---- */

/* Hardware queue q: same bit lkpi80211_queue_stopped() reads. Out-of-range numbers are logged and ignored. */
void linuxkpi_ieee80211_stop_queue(struct ieee80211_hw *hw, int q)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	if (q < 0 || (unsigned int)q >= sizeof(lhw->queue_stopped) * 8) {
		printk(KERN_ERR "lkpi80211: stop_queue: queue %d is out of range\n", q);
		return;
	}
	lhw->queue_stopped |= 1UL << q;
	lkpi80211_stats.queues_stopped++;
}

void linuxkpi_ieee80211_wake_queue(struct ieee80211_hw *hw, int q)
{
	struct lkpi_hw *lhw = lkpi_hw_get(hw);

	if (q < 0 || (unsigned int)q >= sizeof(lhw->queue_stopped) * 8) {
		printk(KERN_ERR "lkpi80211: wake_queue: queue %d is out of range\n", q);
		return;
	}
	lhw->queue_stopped &= ~(1UL << q);
	lkpi80211_stats.queues_woken++;
}

/* This layer has no channel-context list (it does not emulate channel contexts, see lkpi_80211_chanctx.c), so there is
 * nothing to visit: the callback is never called. A driver that needs a context sees none and takes its no-context path. */
void linuxkpi_ieee80211_iterate_chan_contexts(struct ieee80211_hw *hw,
    void (*iterfunc)(struct ieee80211_hw *, struct ieee80211_chanctx_conf *, void *), void *arg)
{
	(void)hw; (void)iterfunc; (void)arg;
}

/* No BSS table: a lookup finds nothing, and there is nothing to release. */
struct cfg80211_bss *linuxkpi_cfg80211_get_bss(struct wiphy *wiphy, struct linuxkpi_ieee80211_channel *chan,
    const uint8_t *bssid, const uint8_t *ssid, size_t ssid_len, enum ieee80211_bss_type bss_type,
    enum ieee80211_privacy privacy)
{
	(void)wiphy; (void)chan; (void)bssid; (void)ssid; (void)ssid_len; (void)bss_type; (void)privacy;
	return NULL;
}

void linuxkpi_cfg80211_put_bss(struct wiphy *wiphy, struct cfg80211_bss *bss)
{
	(void)wiphy; (void)bss;
}
