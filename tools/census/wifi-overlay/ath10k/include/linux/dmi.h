/*
 * dmi.h
 * RTW89 for macOS
 *
 * SMBIOS record header and the table walk. The DMI match types and dmi_first_match / dmi_check_system / dmi_get_system_info are in\n * lkpi/misc.h already; only what the Wi-Fi drivers add is declared here (dmi_walk is declared, not defined).
 *
 * Written for this port from the public API (names, argument order, return values); no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_DMI_H
#define LKPI_DMI_H
#include <lkpi/lkpi.h>

/* the SMBIOS structure header: type, length, handle (SMBIOS specification) */
struct dmi_header {
	u8 type;
	u8 length;
	__le16 handle;
} __packed;
int dmi_walk(void (*decode)(const struct dmi_header *, void *), void *private_data);
#endif
