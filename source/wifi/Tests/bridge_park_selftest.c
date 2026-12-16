/*
 * bridge_park_selftest.c
 * RTW89 for macOS
 *
 * Host gate for the bridge's DMA park (Kexts/RTW89Bridge/bridge_policy.h): a buffer the chip may still address is never
 * handed back to the kernel early, and a parked buffer is only reused for an allocation of the same rounded size.
 * Built three times by Tests/run.sh: the real policy must pass every arm, and each RTWB_MUTANT_PARK_* build must fail one.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdio.h>
#include "../Kexts/RTW89Bridge/bridge_policy.h"

static int pass, fail;

static void arm(const char *name, int ok)
{
	printf("  %s  %s\n", ok ? "ok  " : "FAIL", name);
	if (ok)
		pass++;
	else
		fail++;
}

int main(void)
{
	/* release: the chip is reset and reprogrammed by a later probe before the old addresses are dead */
	arm("a buffer parked when client 5 left is held while client 6 runs", !rtwb_park_release_ok(5, 5));
	arm("... and still held when client 6 leaves (its probe may not have reset the chip)", !rtwb_park_release_ok(5, 6));
	arm("... and released once client 7 has come and gone", rtwb_park_release_ok(5, 7));
	arm("a buffer parked at generation 0 is held through client 1", !rtwb_park_release_ok(0, 1));
	arm("a buffer parked long ago is released", rtwb_park_release_ok(3, 40));

	/* reuse: exact rounded size only, so the accounting and the arena's fixed chunk classes stay exact */
	arm("a 12000-byte request reuses a parked 12 KiB buffer", rtwb_park_reuse_ok(12288, 12000));
	arm("a 12 KiB request reuses a parked 12 KiB buffer", rtwb_park_reuse_ok(12288, 12288));
	arm("a 12 KiB request never takes a parked 16 KiB buffer", !rtwb_park_reuse_ok(16384, 12288));
	arm("a 16 KiB request never takes a parked 12 KiB buffer (too small for the chip)", !rtwb_park_reuse_ok(12288, 16384));
	arm("a 4 KiB request never takes a parked 8 KiB buffer", !rtwb_park_reuse_ok(8192, 4096));

	printf("bridge park: %d passed, %d failed\n", pass, fail);
	return fail ? 1 : 0;
}
