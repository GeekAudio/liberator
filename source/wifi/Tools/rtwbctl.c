/*
 * rtwbctl.c
 * RTW89 for macOS
 *
 * Command-line diagnostic tool for RTW89Bridge.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rtwb.h"
#include "rtw_classify.h"

static int npass, nfail;

static void arm(const char *name, int ok, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void arm(const char *name, int ok, const char *fmt, ...)
{
	va_list ap;

	printf("%s %s  [", ok ? "PASS" : "FAIL", name);
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	printf("]\n");
	if (ok)
		npass++;
	else
		nfail++;
}

static int all_zero(const void *p, size_t n)
{
	const uint8_t *b = p;

	for (size_t i = 0; i < n; i++)
		if (b[i])
			return 0;
	return 1;
}

static int gate(void)
{
	static const uint64_t sizes[3] = { 4096, 65536, RTWB_DMA_MAX_BYTES };
	rtwb_t b, b2;
	rtwb_dma_t d[3], lone;
	uint64_t info[RTWB_INFO_N], cnt = 0;
	uint32_t id = 0, r[RTW_NREG];
	kern_return_t kr;
	int v, ok;

	kr = rtwb_open(&b);
	arm("the bridge opens (root, exclusive) and BAR2 maps", kr == KERN_SUCCESS, "%#x %s", kr, rtwb_err(kr));
	if (kr != KERN_SUCCESS)
		return 1;
	kr = rtwb_info(&b, info);
	arm("info answers", kr == KERN_SUCCESS, "%#x %s", kr, rtwb_err(kr));
	if (kr != KERN_SUCCESS)
		goto out;
	arm("the ABI matches (kext == librtwb)", info[RTWB_INFO_ABI] == RTWB_ABI_VERSION, "kext %llu, lib %u",
	    (unsigned long long)info[RTWB_INFO_ABI], RTWB_ABI_VERSION);
	kr = rtwb_cfg_read(&b, 0, 4, &id);
	arm("config id reads 0x892210ec THROUGH the bridge (not from the match table)",
	    kr == KERN_SUCCESS && id == RTWB_PCI_ID && info[RTWB_INFO_CONFIG_ID] == RTWB_PCI_ID, "%#010x, info %#llx", id,
	    (unsigned long long)info[RTWB_INFO_CONFIG_ID]);
	arm("the user mapping of BAR2 is as long as the kext's BAR2", b.bar2_len == info[RTWB_INFO_BAR2_LEN] &&
	    b.bar2_len >= 0x1000, "user %#llx, kext %#llx", (unsigned long long)b.bar2_len,
	    (unsigned long long)info[RTWB_INFO_BAR2_LEN]);

	for (int i = 0; i < RTW_NREG; i++)
		r[i] = rtwb_r32(&b, rtw_reg_off[i]);
	v = rtw_classify(r);
	arm("the chip answers MMIO through the user mapping: verdict ALIVE", v == RTW_ALIVE,
	    "%s, cut %s, hw_id %#04x, cfg1 %#010x, chipinfo %#010x, iso %#010x, pw %#010x", rtw_verdict_name(v),
	    rtw_cut_name(rtw_cut(r[2])), rtw_hw_id(r[3]), r[2], r[3], r[0], r[1]);

	arm("the bridge reports a DMA mode (MAPPED = IOMMU; PHYS = no IOMMU, contiguous below 4 GiB)",
	    info[RTWB_INFO_MAPPER] == RTWB_DMA_MAPPED || info[RTWB_INFO_MAPPER] == RTWB_DMA_PHYS, "mode %llu %s",
	    (unsigned long long)info[RTWB_INFO_MAPPER], info[RTWB_INFO_MAPPER] == RTWB_DMA_MAPPED ? "MAPPED" :
	    info[RTWB_INFO_MAPPER] == RTWB_DMA_PHYS ? "PHYS" : "UNKNOWN");
	arm("bus lead is OFF after start", info[RTWB_INFO_BUS_LEAD] == 0, "%llu", (unsigned long long)info[RTWB_INFO_BUS_LEAD]);

	kr = rtwb_cfg_write(&b, 0x04, 2, 0x0006);
	arm("a config write to the command register is REFUSED live", kr == kIOReturnBadArgument, "%#x %s", kr, rtwb_err(kr));
	kr = rtwb_cfg_write(&b, 0x18, 4, 0);
	arm("a config write to BAR2 is REFUSED live", kr == kIOReturnBadArgument, "%#x %s", kr, rtwb_err(kr));
	kr = rtwb_cfg_read(&b, 0x1000, 1, &id);
	arm("a config read past 4 KiB is REFUSED live", kr == kIOReturnBadArgument, "%#x %s", kr, rtwb_err(kr));
	kr = rtwb_dma_alloc(&b, 0, &lone);
	arm("a zero-byte DMA allocation is REFUSED live", kr == kIOReturnNoSpace, "%#x %s", kr, rtwb_err(kr));
	kr = rtwb_dma_alloc(&b, RTWB_DMA_MAX_BYTES + 1, &lone);
	arm("a 4 MiB + 1 DMA allocation is REFUSED live", kr == kIOReturnNoSpace, "%#x %s", kr, rtwb_err(kr));
	kr = rtwb_irq_wait(&b, 0, RTWB_IRQ_WAIT_MAX_MS + 1, &cnt);
	arm("a 5001 ms interrupt wait is REFUSED live", kr == kIOReturnBadArgument, "%#x %s", kr, rtwb_err(kr));
	kr = rtwb_open(&b2);
	arm("a second open while the first is held is REFUSED (one client)", kr != KERN_SUCCESS, "%#x %s", kr, rtwb_err(kr));
	if (kr == KERN_SUCCESS)
		rtwb_close(&b2);

	memset(d, 0, sizeof(d));
	ok = 1;
	for (int i = 0; i < 3; i++) {
		kr = rtwb_dma_alloc(&b, sizes[i], &d[i]);
		ok = kr == KERN_SUCCESS && d[i].size == sizes[i] && !(d[i].iova & 4095) && d[i].iova + d[i].size <= (1ull << 32);
		arm("a DMA buffer comes back as ONE page-aligned IOVA below 4 GiB", ok, "%llu B: %#x %s, iova %#llx+%#llx",
		    (unsigned long long)sizes[i], kr, rtwb_err(kr), (unsigned long long)d[i].iova, (unsigned long long)d[i].size);
		if (kr != KERN_SUCCESS)
			continue;
		arm("a new DMA buffer arrives ZEROED (no recycled kernel bytes)", all_zero(d[i].va, d[i].size), "%llu B",
		    (unsigned long long)d[i].size);
		memset(d[i].va, 0xA5 ^ i, d[i].size);
		arm("the CPU mapping reads back what it wrote", ((uint8_t *)d[i].va)[d[i].size - 1] == (0xA5 ^ i), "last byte %#x",
		    ((uint8_t *)d[i].va)[d[i].size - 1]);
	}
	ok = d[0].iova != d[1].iova && d[1].iova != d[2].iova && d[0].iova != d[2].iova;
	arm("three live buffers have three different IOVAs", ok, "%#llx %#llx %#llx", (unsigned long long)d[0].iova,
	    (unsigned long long)d[1].iova, (unsigned long long)d[2].iova);

	if (d[0].handle) {
		kr = rtwb_bus_lead(&b, 1);
		arm("bus lead turns ON (the MAC is off: no DMA engine runs)", kr == KERN_SUCCESS, "%#x %s", kr, rtwb_err(kr));
		kr = rtwb_dma_free(&b, &d[0]);
		arm("a DMA free while bus lead is ON is REFUSED live", kr == kIOReturnBusy, "%#x %s", kr, rtwb_err(kr));
		kr = rtwb_bus_lead(&b, 0);
		arm("bus lead turns OFF", kr == KERN_SUCCESS, "%#x %s", kr, rtwb_err(kr));
	}
	ok = 1;
	for (int i = 0; i < 3; i++)
		if (d[i].handle && rtwb_dma_free(&b, &d[i]) != KERN_SUCCESS)
			ok = 0;
	rtwb_info(&b, info);
	arm("every buffer frees with bus lead off, and the kext counts 0 buffers / 0 bytes", ok &&
	    info[RTWB_INFO_DMA_BUFS] == 0 && info[RTWB_INFO_DMA_BYTES] == 0, "bufs %llu, bytes %llu",
	    (unsigned long long)info[RTWB_INFO_DMA_BUFS], (unsigned long long)info[RTWB_INFO_DMA_BYTES]);

	arm("an MSI vector exists", info[RTWB_INFO_MSI_INDEX] != UINT64_MAX, "index %lld",
	    (long long)info[RTWB_INFO_MSI_INDEX]);
	if (info[RTWB_INFO_MSI_INDEX] != UINT64_MAX) {
		uint64_t before = info[RTWB_INFO_IRQ_COUNT];
		kr = rtwb_irq_arm(&b, 1);
		arm("the interrupt arms", kr == KERN_SUCCESS, "%#x %s", kr, rtwb_err(kr));
		kr = rtwb_irq_wait(&b, before, 200, &cnt);
		arm("an armed 200 ms wait with the chip's IMR off times out, count unchanged (no storm)",
		    kr == KERN_SUCCESS && cnt == before, "%#x %s, count %llu -> %llu", kr, rtwb_err(kr),
		    (unsigned long long)before, (unsigned long long)cnt);
		rtwb_irq_arm(&b, 0);
	}
	rtwb_info(&b, info);
	arm("the gate leaves bus lead OFF and the interrupt disarmed", !info[RTWB_INFO_BUS_LEAD] && !info[RTWB_INFO_IRQ_ARMED],
	    "lead %llu, armed %llu", (unsigned long long)info[RTWB_INFO_BUS_LEAD], (unsigned long long)info[RTWB_INFO_IRQ_ARMED]);
out:
	rtwb_close(&b);
	printf("RTWBGATE %s: %d pass, %d fail\n", nfail ? "FAIL" : "PASS", npass, nfail);
	return nfail ? 1 : 0;
}

int main(int argc, char **argv)
{
	rtwb_t b;
	uint64_t info[RTWB_INFO_N];
	kern_return_t kr;

	if (argc >= 2 && !strcmp(argv[1], "gate"))
		return gate();
	if (argc < 2 || (strcmp(argv[1], "info") && strcmp(argv[1], "cfgdump") && strcmp(argv[1], "r32"))) {
		fprintf(stderr, "usage: rtwbctl gate | info | cfgdump | r32 <off>\n");
		return 2;
	}
	kr = rtwb_open(&b);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "rtwbctl: open: %#x %s\n", kr, rtwb_err(kr));
		return 1;
	}
	if (!strcmp(argv[1], "info")) {
		static const char *const n[RTWB_INFO_N] = { "abi", "config_id", "bar2_len", "mapper", "bus_lead",
			"irq_armed", "irq_count", "msi_index", "dma_bufs", "dma_bytes" };
		kr = rtwb_info(&b, info);
		for (int i = 0; kr == KERN_SUCCESS && i < RTWB_INFO_N; i++)
			printf("%-10s %#llx\n", n[i], (unsigned long long)info[i]);
	} else if (!strcmp(argv[1], "cfgdump")) {
		for (uint32_t off = 0; off < 0x100 && kr == KERN_SUCCESS; off += 4) {
			uint32_t v = 0;
			kr = rtwb_cfg_read(&b, off, 4, &v);
			if (off % 16 == 0)
				printf("%s%03x:", off ? "\n" : "", off);
			printf(" %08x", v);
		}
		printf("\n");
	} else {
		char *end;
		unsigned long off = argc > 2 ? strtoul(argv[2], &end, 0) : 0;
		if (argc < 3 || *end) {
			fprintf(stderr, "usage: rtwbctl r32 <off>\n");
			rtwb_close(&b);
			return 2;
		}
		printf("%#06lx %#010x\n", off, rtwb_r32(&b, (uint32_t)off));
	}
	if (kr != KERN_SUCCESS)
		fprintf(stderr, "rtwbctl: %#x %s\n", kr, rtwb_err(kr));
	rtwb_close(&b);
	return kr == KERN_SUCCESS ? 0 : 1;
}
