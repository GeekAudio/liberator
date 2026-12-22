/*
 * lkpi_80211_rate.c
 * RTW89 for macOS
 *
 * Channel/frequency conversion and PHY bitrate computation.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lkpi_80211.h"

uint32_t
linuxkpi_ieee80211_channel_to_frequency(uint32_t channel, enum nl80211_band band)
{
	if (channel == 0)
		return 0;

	switch (band) {
	case NL80211_BAND_2GHZ:

		if (channel == 14)
			return 2484;
		if (channel < 14)
			return 2407 + channel * 5;
		return 0;
	case NL80211_BAND_5GHZ:

		if (channel >= 182 && channel <= 196)
			return 4000 + channel * 5;
		return 5000 + channel * 5;
	case NL80211_BAND_6GHZ:

		if (channel == 2)
			return 5935;
		if (channel <= 233)
			return 5950 + channel * 5;
		return 0;
	case NL80211_BAND_60GHZ:
		if (channel < 7)
			return 56160 + channel * 2160;
		return 0;
	default:
		return 0;
	}
}

struct lkpi_mcs {
	uint16_t	bpscs;
	uint16_t	rnum, rden;
};

static const struct lkpi_mcs lkpi_mcs_tab[] = {
	{ 1, 1, 2 },
	{ 2, 1, 2 },
	{ 2, 3, 4 },
	{ 4, 1, 2 },
	{ 4, 3, 4 },
	{ 6, 2, 3 },
	{ 6, 3, 4 },
	{ 6, 5, 6 },
	{ 8, 3, 4 },
	{ 8, 5, 6 },
	{ 10, 3, 4 },
	{ 10, 5, 6 },
	{ 12, 3, 4 },
	{ 12, 5, 6 },
};

static const uint16_t lkpi_nsd_ht[] = {
	[RATE_INFO_BW_20] = 52, [RATE_INFO_BW_40] = 108, [RATE_INFO_BW_80] = 234, [RATE_INFO_BW_160] = 468,
};
static const uint16_t lkpi_nsd_he[] = {
	[RATE_INFO_BW_20] = 234, [RATE_INFO_BW_40] = 468, [RATE_INFO_BW_80] = 980, [RATE_INFO_BW_160] = 1960,
	[RATE_INFO_BW_320] = 3920,
};

static const uint16_t lkpi_nsd_ru[] = { 24, 48, 102, 234, 468, 980, 1960 };

static uint32_t
lkpi_rate_100kbps(uint32_t nsd, const struct lkpi_mcs *m, uint32_t nss, uint32_t symbol_ns)
{
	uint64_t bits;

	if (nsd == 0 || nss == 0 || symbol_ns == 0)
		return 0;
	bits = (uint64_t)nsd * m->bpscs * nss * m->rnum;
	return (uint32_t)((bits * 10000ULL) / ((uint64_t)m->rden * symbol_ns));
}

static uint32_t
lkpi_nsd_of(struct rate_info *rate, const uint16_t *tab, size_t n, const uint8_t *ru_alloc)
{
	if (ru_alloc != NULL && *ru_alloc < ARRAY_SIZE(lkpi_nsd_ru))
		return lkpi_nsd_ru[*ru_alloc];
	if (rate->bw >= n)
		return 0;
	return tab[rate->bw];
}

uint32_t
linuxkpi_cfg80211_calculate_bitrate(struct rate_info *rate)
{
	const struct lkpi_mcs *m;
	uint32_t nsd, nss, idx, symbol_ns, gi_ns;

	if (rate == NULL)
		return 0;

	if ((rate->flags & (RATE_INFO_FLAGS_MCS | RATE_INFO_FLAGS_VHT_MCS |
	    RATE_INFO_FLAGS_HE_MCS | RATE_INFO_FLAGS_EHT_MCS)) == 0)
		return rate->legacy;

	if (rate->flags & RATE_INFO_FLAGS_MCS) {

		idx = rate->mcs & 0x07;
		nss = (uint32_t)(rate->mcs / 8) + 1;
		nsd = lkpi_nsd_of(rate, lkpi_nsd_ht, ARRAY_SIZE(lkpi_nsd_ht), NULL);
		symbol_ns = (rate->flags & RATE_INFO_FLAGS_SHORT_GI) ? 3600 : 4000;
		if (idx >= 8)
			goto unknown;
	} else if (rate->flags & RATE_INFO_FLAGS_VHT_MCS) {
		idx = rate->mcs;
		nss = rate->nss;
		nsd = lkpi_nsd_of(rate, lkpi_nsd_ht, ARRAY_SIZE(lkpi_nsd_ht), NULL);
		symbol_ns = (rate->flags & RATE_INFO_FLAGS_SHORT_GI) ? 3600 : 4000;
		if (idx > 9)
			goto unknown;
	} else {

		bool eht = (rate->flags & RATE_INFO_FLAGS_EHT_MCS) != 0;
		uint8_t gi = eht ? rate->eht_gi : rate->he_gi;
		const uint8_t *ru = NULL;

		switch (gi) {
		case 0: gi_ns = 800; break;
		case 1: gi_ns = 1600; break;
		case 2: gi_ns = 3200; break;
		default: goto unknown;
		}
		symbol_ns = 12800 + gi_ns;
		idx = rate->mcs;
		nss = rate->nss;
		if (rate->bw == RATE_INFO_BW_HE_RU || rate->bw == RATE_INFO_BW_EHT_RU)
			ru = &rate->he_ru_alloc;
		nsd = lkpi_nsd_of(rate, lkpi_nsd_he, ARRAY_SIZE(lkpi_nsd_he), ru);
		if (idx > (eht ? 13u : 11u))
			goto unknown;
	}

	if (idx >= ARRAY_SIZE(lkpi_mcs_tab) || nsd == 0 || nss == 0)
		goto unknown;
	m = &lkpi_mcs_tab[idx];
	return lkpi_rate_100kbps(nsd, m, nss, symbol_ns);

unknown:
	lkpi80211_stats.bitrate_unknown++;
	{
		static unsigned long n;

		if (++n == 1)
			printk(KERN_DEBUG "lkpi80211: calculate_bitrate: no row for flags 0x%x bw %u mcs %u nss %u — "
			    "reporting 0\n", rate->flags, rate->bw, rate->mcs, rate->nss);
	}
	return 0;
}

/*
 * Centre frequency in MHz to channel number, by the rules cfg80211 uses (ieee80211_freq_khz_to_channel). 0 means "not a channel".
 * The second argument carries nothing here: the frequency alone decides, including the 6 GHz channel 2 at 5935 MHz.
 */
uint32_t
linuxkpi_ieee80211_frequency_to_channel(uint32_t freq, uint32_t flags)
{
	(void)flags;
	if (freq == 2484)
		return 14;
	if (freq < 2484)
		return freq >= 2412 ? (freq - 2407) / 5 : 0;
	if (freq >= 4910 && freq <= 4980)
		return (freq - 4000) / 5;
	if (freq < 5925)
		return freq >= 5005 ? (freq - 5000) / 5 : 0;
	if (freq == 5935)
		return 2;
	if (freq <= 45000)
		return (freq - 5950) / 5;
	if (freq >= 58320 && freq <= 70200)
		return (freq - 56160) / 2160;
	return 0;
}
