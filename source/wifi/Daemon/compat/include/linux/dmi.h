/*
 * dmi.h
 * RTW89 for macOS
 *
 * LinuxKPI compatibility header for <linux/dmi.h>.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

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
