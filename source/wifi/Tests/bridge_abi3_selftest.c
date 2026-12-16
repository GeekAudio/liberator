/*
 * bridge_abi3_selftest.c
 * RTW89 for macOS
 *
 * Host gate for the bridge's ABI 3 handshake (BAR 0): the daemon's own host layer (Daemon/rt/host_pci.c) and the host library
 * (Kexts/RTW89Bridge/rtwb.c) run against a fake IOKit that answers the way a kext of each kind would. No kext is loaded and no
 * hardware is touched. The rule that turns "no ABI 3" into a refusal and its log line lives in lkpi_pci.c (lkpi_rt_probe) and
 * reads lkpi_host_bridge_abi3(); this gate proves that value for each kind of kext.
 *
 *   make test-abi3
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mach/mach.h>
#include <IOKit/IOReturn.h>

#include "rtw89bridge_abi.h"
#include <lkpi/host.h>

/* ---- the fake kext ------------------------------------------------------------------------------------------------- */

struct fake {
	int abi3;                 /* 1: answers RTWB_SEL_INFO2; 0: an ABI 2 kext, which answers "bad argument" */
	uint64_t bar0_len;        /* what INFO2 reports */
	uint64_t flags;           /* RTWB_INFO2_FLAGS */
	int bar2_fail;            /* the BAR 2 mapping is refused */
	int bar0_fail;            /* the BAR 0 mapping is refused */
	int calls[RTWB_SEL_COUNT + 1];
	unsigned last_info_outcnt;
	int maps[4], unmaps[4], opens, closes;
	uint8_t mem2[0x4000], mem0[0x4000];
};

static struct fake F;

static void fake_reset(void)
{
	memset(&F, 0, sizeof(F));
}

const mach_port_t kIOMainPortDefault = 0;

void *IOServiceMatching(const char *name)
{
	(void)name;
	return (void *)1;
}

mach_port_t IOServiceGetMatchingService(mach_port_t main_port, void *matching)
{
	(void)main_port;
	(void)matching;
	return 5;
}

kern_return_t IOObjectRelease(mach_port_t obj)
{
	(void)obj;
	return KERN_SUCCESS;
}

kern_return_t IOServiceOpen(mach_port_t service, mach_port_t task, uint32_t type, mach_port_t *conn)
{
	(void)service;
	(void)task;
	(void)type;
	F.opens++;
	*conn = 7;
	return KERN_SUCCESS;
}

kern_return_t IOServiceClose(mach_port_t conn)
{
	(void)conn;
	F.closes++;
	return KERN_SUCCESS;
}

kern_return_t IOConnectCallScalarMethod(mach_port_t conn, uint32_t sel, const uint64_t *in, uint32_t nin, uint64_t *out,
                                        uint32_t *nout)
{
	(void)conn;
	(void)in;
	(void)nin;
	if (sel <= RTWB_SEL_COUNT)
		F.calls[sel]++;
	switch (sel) {
	case RTWB_SEL_INFO:
		F.last_info_outcnt = nout ? *nout : 0;
		if (!nout || *nout != RTWB_INFO_N)    /* the kernel rejects a call whose output count is not its own */
			return kIOReturnBadArgument;
		memset(out, 0, sizeof(uint64_t) * RTWB_INFO_N);
		out[RTWB_INFO_ABI] = RTWB_ABI_VERSION;
		out[RTWB_INFO_CONFIG_ID] = RTWB_PCI_ID;
		out[RTWB_INFO_BAR2_LEN] = F.bar2_fail ? 0 : sizeof(F.mem2);
		return KERN_SUCCESS;
	case RTWB_SEL_INFO2:
		if (!F.abi3 || !nout || *nout != RTWB_INFO2_N)
			return kIOReturnBadArgument;
		out[RTWB_INFO2_ABI] = RTWB_ABI_VERSION_BAR0;
		out[RTWB_INFO2_BAR0_LEN] = F.bar0_len;
		out[RTWB_INFO2_FLAGS] = F.flags;
		return KERN_SUCCESS;
	}
	return kIOReturnBadArgument;
}

kern_return_t IOConnectMapMemory64(mach_port_t conn, uint32_t type, mach_port_t task, mach_vm_address_t *addr,
                                   mach_vm_size_t *size, uint32_t options)
{
	(void)conn;
	(void)task;
	(void)options;
	if (type < 4)
		F.maps[type]++;
	if (type == RTWB_MEM_BAR2 && !F.bar2_fail) {
		*addr = (mach_vm_address_t)(uintptr_t)F.mem2;
		*size = sizeof(F.mem2);
		return KERN_SUCCESS;
	}
	if (type == RTWB_MEM_BAR0 && !F.bar0_fail && F.bar0_len) {
		*addr = (mach_vm_address_t)(uintptr_t)F.mem0;
		*size = F.bar0_len < sizeof(F.mem0) ? F.bar0_len : sizeof(F.mem0);
		return KERN_SUCCESS;
	}
	return kIOReturnNotFound;
}

kern_return_t IOConnectUnmapMemory64(mach_port_t conn, uint32_t type, mach_port_t task, mach_vm_address_t addr)
{
	(void)conn;
	(void)task;
	(void)addr;
	if (type < 4)
		F.unmaps[type]++;
	return KERN_SUCCESS;
}

/* ---- the arms ------------------------------------------------------------------------------------------------------ */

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
	uint64_t len = 0, flags = 0, info[RTWB_INFO_N];
	int32_t kr;

	/* 1. an ABI 3 kext on a personality that exposes no BAR 0 (the Realtek one): the BAR 2 path is what it always was */
	fake_reset();
	F.abi3 = 1;
	kr = lkpi_host_bridge_open();
	arm("ABI 3 kext, no BAR 0: the bridge opens", kr == 0);
	arm("... and the daemon sees ABI 3, no flags", lkpi_host_bridge_abi3(&flags) == 1 && flags == 0);
	arm("... BAR 2 is mapped with its full length", lkpi_host_bridge_bar2(&len) == (void *)F.mem2 && len == sizeof(F.mem2));
	arm("... BAR 0 is not mapped and the kext was never asked for it", lkpi_host_bridge_bar0(&len) == NULL && len == 0 &&
	    F.maps[RTWB_MEM_BAR0] == 0 && F.maps[RTWB_MEM_BAR2] == 1);
	arm("... INFO2 was asked exactly once", F.calls[RTWB_SEL_INFO2] == 1);
	lkpi_host_bridge_close();
	arm("... closing unmaps BAR 2 once and BAR 0 never, and closes the connection", F.unmaps[RTWB_MEM_BAR2] == 1 &&
	    F.unmaps[RTWB_MEM_BAR0] == 0 && F.closes == 1);

	/* 2. an ABI 2 kext: INFO2 answers "bad argument". The daemon opens (BAR 2 works) but abi3() is 0, which is the condition
	 * lkpi_rt_probe refuses on with its one log line */
	fake_reset();
	kr = lkpi_host_bridge_open();
	arm("ABI 2 kext: the host layer still opens (BAR 2 path)", kr == 0 && lkpi_host_bridge_bar2(&len) == (void *)F.mem2);
	arm("... abi3() is 0, so the probe refuses with 'bridge kext speaks ABI 2'", lkpi_host_bridge_abi3(&flags) == 0 && flags == 0);
	arm("... BAR 0 is absent", lkpi_host_bridge_bar0(&len) == NULL && F.maps[RTWB_MEM_BAR0] == 0);
	lkpi_host_bridge_close();

	/* 3. an ABI 3 kext on a personality with BAR 2 optional and BAR 0 exposed (a MediaTek card) */
	fake_reset();
	F.abi3 = 1;
	F.bar2_fail = 1;
	F.bar0_len = 0x2000;
	F.flags = RTWB_INFO2_F_BAR2_ABSENT;
	kr = lkpi_host_bridge_open();
	arm("BAR 2 optional, BAR 0 exposed: the bridge opens without BAR 2", kr == 0);
	arm("... BAR 2 is NULL, BAR 0 is mapped with the length the kext gave",
	    lkpi_host_bridge_bar2(&len) == NULL && lkpi_host_bridge_bar0(&len) == (void *)F.mem0 && len == 0x2000);
	arm("... the daemon sees the 'BAR 2 absent' flag", lkpi_host_bridge_abi3(&flags) == 1 && (flags & LKPI_HOST_INFO2_F_BAR2_ABSENT));
	lkpi_host_bridge_close();
	arm("... closing unmaps BAR 0 and not BAR 2", F.unmaps[RTWB_MEM_BAR0] == 1 && F.unmaps[RTWB_MEM_BAR2] == 0);

	/* 4. BAR 2 will not map and the kext did not say it is optional (a broken Realtek card): refused, nothing left open */
	fake_reset();
	F.abi3 = 1;
	F.bar2_fail = 1;
	kr = lkpi_host_bridge_open();
	arm("BAR 2 missing and not optional: open fails", kr != 0 && !lkpi_host_bridge_is_open());
	arm("... the connection was closed and nothing is mapped", F.closes == F.opens && F.unmaps[RTWB_MEM_BAR2] == 0 &&
	    F.unmaps[RTWB_MEM_BAR0] == 0);

	/* 5. the kext announces a BAR 0 but it will not map: open fails and BAR 2 is unmapped again */
	fake_reset();
	F.abi3 = 1;
	F.bar0_len = 0x1000;
	F.bar0_fail = 1;
	kr = lkpi_host_bridge_open();
	arm("BAR 0 announced but unmappable: open fails", kr != 0 && !lkpi_host_bridge_is_open());
	arm("... BAR 2 was unmapped again and the connection closed", F.unmaps[RTWB_MEM_BAR2] == 1 && F.closes == F.opens);

	/* 6. an ABI 2 style caller: only RTWB_SEL_INFO, ten outputs, ABI word 2, nothing new asked */
	fake_reset();
	F.abi3 = 1;
	kr = lkpi_host_bridge_open();
	{
		int before = F.calls[RTWB_SEL_INFO2];

		kr = lkpi_host_bridge_info(info, LKPI_HOST_INFO_N);
		arm("2-style INFO call: ten outputs, ABI word 2 (what an ABI 2 daemon checks)", kr == 0 &&
		    F.last_info_outcnt == RTWB_INFO_N && info[LKPI_HOST_INFO_ABI] == LKPI_HOST_ABI_VERSION && LKPI_HOST_ABI_VERSION == 2u);
		arm("... and it asks nothing of INFO2", F.calls[RTWB_SEL_INFO2] == before);
	}
	lkpi_host_bridge_close();

	printf("%d checks, %d failures\n", pass + fail, fail);
	return fail ? 1 : 0;
}
