/*
 * fix_mac80211.h
 * RTW89 for macOS
 *
 * Corrections applied after the FreeBSD <net/mac80211.h> to match the Linux interface rtw89 expects.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_FIX_MAC80211_H
#define LKPI_FIX_MAC80211_H

struct ieee80211_sta *__ieee80211_iterate_stations(struct ieee80211_hw *hw, struct ieee80211_sta *prev);
#define for_each_station(sta, hw) \
	for ((sta) = __ieee80211_iterate_stations((hw), NULL); (sta); (sta) = __ieee80211_iterate_stations((hw), (sta)))

/* LEDs: there is no LED class in the daemon (CONFIG_MAC80211_LEDS is off), so a trigger name is never made. */
struct ieee80211_tpt_blink {
	int throughput;
	int blink_time;
};
#define IEEE80211_TPT_LEDTRIG_FL_RADIO	BIT(0)
#define IEEE80211_TPT_LEDTRIG_FL_WORK	BIT(1)
#define IEEE80211_TPT_LEDTRIG_FL_CONNECTED	BIT(2)
static inline char *ieee80211_create_tpt_led_trigger(struct ieee80211_hw *hw, unsigned int flags,
    const struct ieee80211_tpt_blink *blink_table, unsigned int blink_table_len)
{
	(void)hw; (void)flags; (void)blink_table; (void)blink_table_len;
	return NULL;
}
static inline char *ieee80211_get_tx_led_name(struct ieee80211_hw *hw) { (void)hw; return NULL; }
static inline char *ieee80211_get_rx_led_name(struct ieee80211_hw *hw) { (void)hw; return NULL; }

#endif
