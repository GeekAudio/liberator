/*
 * lkpi_80211_chanctx.c
 * RTW89 for macOS
 *
 * mac80211's channel-context emulation hooks.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

static void __attribute__((noreturn))
lkpi_chanctx_unimplemented(const char *fn)
{
	printk(KERN_ERR "lkpi80211: %s: mac80211 channel-context EMULATION is not implemented in this layer.\n", fn);
	printk(KERN_ERR "lkpi80211: %s: reached because rtw89 took its no_chanctx path — the firmware did not advertise "
	    "SCAN_OFFLOAD and BEACON_FILTER, or the chip reported support_chanctx_num == 0. Emulation needs the "
	    "hw->conf/ops->config() channel path, which belongs to the upper half and does not exist yet.\n", fn);
	lkpi_panic("lkpi80211: %s is not implemented — aborting instead of reporting a channel change that did not "
	    "happen", fn);
}

int
ieee80211_emulate_add_chanctx(struct ieee80211_hw *hw, struct ieee80211_chanctx_conf *conf)
{
	(void)hw;
	(void)conf;
	lkpi_chanctx_unimplemented(__func__);
}

void
ieee80211_emulate_remove_chanctx(struct ieee80211_hw *hw, struct ieee80211_chanctx_conf *conf)
{
	(void)hw;
	(void)conf;
	lkpi_chanctx_unimplemented(__func__);
}

void
ieee80211_emulate_change_chanctx(struct ieee80211_hw *hw, struct ieee80211_chanctx_conf *conf, uint32_t changed)
{
	(void)hw;
	(void)conf;
	(void)changed;
	lkpi_chanctx_unimplemented(__func__);
}

int
ieee80211_emulate_switch_vif_chanctx(struct ieee80211_hw *hw, struct ieee80211_vif_chanctx_switch *vifs, int n_vifs,
    enum ieee80211_chanctx_switch_mode mode)
{
	(void)hw;
	(void)vifs;
	(void)n_vifs;
	(void)mode;
	lkpi_chanctx_unimplemented(__func__);
}

struct ieee80211_chanctx_conf *
lkpi80211_add_chanctx(struct ieee80211_hw *hw, struct linuxkpi_ieee80211_channel *chan,
    enum nl80211_chan_width width)
{
	struct lkpi_chanctx *lctx;

	if (hw == NULL || chan == NULL) {
		printk(KERN_ERR "lkpi80211: add_chanctx: no channel — rtw89 would dereference ctx->def.chan\n");
		return NULL;
	}

	lctx = kzalloc(sizeof(*lctx) + hw->chanctx_data_size, GFP_KERNEL);
	if (lctx == NULL)
		return NULL;
	lctx->lhw = lkpi_hw_get(hw);
	lctx->conf.def.chan = chan;
	lctx->conf.def.width = width;

	lctx->conf.def.center_freq1 = chan->center_freq;

	lctx->conf.min_def = lctx->conf.def;
	lctx->conf.rx_chains_static = 1;
	lctx->conf.rx_chains_dynamic = 1;
	lctx->conf.radar_enabled = (chan->flags & IEEE80211_CHAN_RADAR) != 0;
	return &lctx->conf;
}

void
lkpi80211_del_chanctx(struct ieee80211_chanctx_conf *ctx)
{

	if (ctx == NULL)
		return;
	kfree(lkpi_chanctx_get(ctx));
}
