/*
 * rtw_classify.h
 * RTW89 for macOS
 *
 * Identification of Realtek RTL8922AE chips from their system registers.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW_CLASSIFY_H
#define RTW_CLASSIFY_H

#include <stdint.h>

#define RTW_R_SYS_ISO_CTRL 0x0000u
#define RTW_R_SYS_PW_CTRL  0x0004u
#define RTW_R_SYS_CFG1     0x00F0u
#define RTW_R_SYS_CHIPINFO 0x00FCu
#define RTW_NREG 4

#define RTW_R32_EA   0xEAEAEAEAu
#define RTW_R32_DEAD 0xDEADBEEFu

static const uint32_t rtw_reg_off[RTW_NREG] = {
	RTW_R_SYS_ISO_CTRL, RTW_R_SYS_PW_CTRL, RTW_R_SYS_CFG1, RTW_R_SYS_CHIPINFO,
};

enum rtw_verdict {
	RTW_ALIVE = 0,
	RTW_NO_RESPONSE,
	RTW_DEAD_MARKER,
	RTW_ALL_ZERO,
};

static inline const char *rtw_verdict_name(int v)
{
	switch (v) {
	case RTW_ALIVE:       return "ALIVE";
	case RTW_NO_RESPONSE: return "NO-RESPONSE";
	case RTW_DEAD_MARKER: return "DEAD-MARKER";
	case RTW_ALL_ZERO:    return "ALL-ZERO";
	}
	return "?";
}

static inline int rtw_classify(const uint32_t r[RTW_NREG])
{
	int i, zeros = 0;

	for (i = 0; i < RTW_NREG; i++) {
		if (r[i] == 0xFFFFFFFFu)
			return RTW_NO_RESPONSE;
		if (r[i] == RTW_R32_EA || r[i] == RTW_R32_DEAD)
			return RTW_DEAD_MARKER;
		if (r[i] == 0)
			zeros++;
	}
	return zeros == RTW_NREG ? RTW_ALL_ZERO : RTW_ALIVE;
}

static inline uint32_t rtw_cut(uint32_t sys_cfg1)      { return (sys_cfg1 >> 12) & 0xFu; }
static inline uint32_t rtw_hw_id(uint32_t sys_chipinfo) { return sys_chipinfo & 0xFFu; }

static inline const char *rtw_cut_name(uint32_t cv)
{
	static const char *const n[] = { "CAV", "CBV", "CCV", "CDV", "CEV", "CFV" };
	return cv < sizeof(n) / sizeof(n[0]) ? n[cv] : "CV-INVALID";
}

#endif
