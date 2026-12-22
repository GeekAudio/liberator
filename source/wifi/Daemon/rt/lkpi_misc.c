/*
 * lkpi_misc.c
 * RTW89 for macOS
 *
 * Randomness and DMI.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

void get_random_bytes(void *buf, size_t len)
{
	if (!buf || len == 0)
		return;
	lkpi_host_random(buf, len);
}

u32 get_random_u32(void)
{
	u32 v;

	lkpi_host_random(&v, sizeof(v));
	return v;
}

u16 get_random_u16(void)
{
	u16 v;

	lkpi_host_random(&v, sizeof(v));
	return v;
}

u8 get_random_u8(void)
{
	u8 v;

	lkpi_host_random(&v, sizeof(v));
	return v;
}

u64 get_random_u64(void)
{
	u64 v;

	lkpi_host_random(&v, sizeof(v));
	return v;
}

u32 get_random_u32_below(u32 ceil)
{

	return lkpi_host_random_below(ceil);
}

static bool dmi_said;

static void dmi_say(const char *what, const char *ident)
{
	if (dmi_said)
		return;
	dmi_said = true;
	printk(KERN_INFO "dmi: %s disabled on this platform (SMBIOS is a Mac identity, not the board's); "
	       "first entry \"%s\" and every other quirk reads as NOT MATCHED\n", what, ident ? ident : "?");
}

const struct dmi_system_id *dmi_first_match(const struct dmi_system_id *list)
{
	dmi_say("quirk matching", list ? list->ident : NULL);
	return NULL;
}

int dmi_check_system(const struct dmi_system_id *list)
{
	dmi_say("quirk matching", list ? list->ident : NULL);
	return 0;
}

const char *dmi_get_system_info(int field)
{

	(void)field;
	dmi_say("system info", NULL);
	return NULL;
}

unsigned lkpi_dmi_asked(void)
{
	return dmi_said ? 1u : 0u;
}
