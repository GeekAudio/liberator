/*
 * lkpi_pci.c
 * RTW89 for macOS
 *
 * The PCI bus: config space, BAR2, MSI, the IRQ thread, and driver registration.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

#define MAX_DRIVERS 4
#define IRQ_TOKEN 1u

struct lkpi_pci {
	void __iomem *bar2;
	u64 bar2_len;
	void __iomem *bar0;	/* only when the kext exposes BAR 0 (ABI 3 personality that asks for it) */
	u64 bar0_len;

	uint64_t irq_handle;
	uint64_t irq_tid;
	int irq_run;
	int irq_started;
	int in_handler;
	struct lkpi_waitq irq_idle;
	irq_handler_t handler;
	irq_handler_t thread_fn;
	void *dev_id;
	char irq_name[32];
	unsigned int vectors;
	u64 msi_seen;
	unsigned long spurious;
	unsigned long handled;
};

static struct pci_dev g_pdev;
static struct lkpi_pci g_lkpi;
static struct pci_driver *drivers[MAX_DRIVERS];
static unsigned driver_count;
static struct pci_driver *bound;
static u64 dma_mask_store = 0xffffffffull;

int lkpi_pci_register_driver(struct pci_driver *drv)
{
	if (!drv || !drv->probe)
		return -EINVAL;
	if (driver_count >= MAX_DRIVERS)
		return -ENOSPC;
	drivers[driver_count++] = drv;

	return 0;
}

void lkpi_pci_unregister_driver(struct pci_driver *drv)
{
	for (unsigned i = 0; i < driver_count; i++)
		if (drivers[i] == drv) {
			for (unsigned j = i; j + 1 < driver_count; j++)
				drivers[j] = drivers[j + 1];
			driver_count--;
			return;
		}
}

static int cfg_rd(int where, unsigned width, u32 *val)
{
	int32_t kr;

	if (where < 0 || (u32)where + width > LKPI_HOST_CFG_LIMIT)
		return -EINVAL;
	kr = lkpi_host_cfg_read((u32)where, width, val);
	if (kr != 0) {

		printk(KERN_ERR "pci: config read %u@0x%x failed: %s\n", width, where, lkpi_host_kr_str(kr));
		*val = 0;
		return -EIO;
	}
	return 0;
}

static int cfg_wr(int where, unsigned width, u32 val)
{
	int32_t kr;

	if (where < 0 || (u32)where + width > LKPI_HOST_CFG_LIMIT)
		return -EINVAL;
	kr = lkpi_host_cfg_write((u32)where, width, val);
	if (kr != 0) {
		printk(KERN_ERR "pci: config write %u@0x%x = 0x%x failed: %s\n", width, where, val,
		       lkpi_host_kr_str(kr));
		return -EIO;
	}
	return 0;
}

int pci_read_config_byte(const struct pci_dev *pdev, int where, u8 *val)
{
	u32 v = 0;
	int rc;

	(void)pdev;
	rc = cfg_rd(where, 1, &v);
	*val = (u8)v;
	return rc;
}

int pci_read_config_word(const struct pci_dev *pdev, int where, u16 *val)
{
	u32 v = 0;
	int rc;

	(void)pdev;
	rc = cfg_rd(where, 2, &v);
	*val = (u16)v;
	return rc;
}

int pci_read_config_dword(const struct pci_dev *pdev, int where, u32 *val)
{
	(void)pdev;
	return cfg_rd(where, 4, val);
}

int pci_write_config_byte(const struct pci_dev *pdev, int where, u8 val)
{
	(void)pdev;
	return cfg_wr(where, 1, val);
}

int pci_write_config_word(const struct pci_dev *pdev, int where, u16 val)
{
	(void)pdev;
	return cfg_wr(where, 2, val);
}

int pci_write_config_dword(const struct pci_dev *pdev, int where, u32 val)
{
	(void)pdev;
	return cfg_wr(where, 4, val);
}

int pci_clear_and_set_config_dword(const struct pci_dev *pdev, int pos, u32 clear, u32 set)
{
	u32 v = 0;
	int rc = cfg_rd(pos, 4, &v);

	(void)pdev;
	if (rc)
		return rc;

	v = (v & ~clear) | set;
	return cfg_wr(pos, 4, v);
}

u8 pci_find_capability(struct pci_dev *pdev, int cap)
{
	u8 pos = 0;
	u16 status = 0;

	if (pci_read_config_word(pdev, PCI_STATUS, &status) || !(status & PCI_STATUS_CAP_LIST))
		return 0;
	if (pci_read_config_byte(pdev, PCI_CAPABILITY_LIST, &pos))
		return 0;

	for (int hop = 0; hop < 48 && pos >= 0x40; hop++) {
		u8 id = 0, next = 0;

		pos &= (u8)~3u;
		if (pci_read_config_byte(pdev, pos, &id))
			return 0;
		if (id == cap)
			return pos;
		if (pci_read_config_byte(pdev, pos + 1, &next))
			return 0;
		pos = next;
	}
	return 0;
}

u16 pci_find_ext_capability(struct pci_dev *pdev, int cap)
{
	u16 pos = 0x100;

	for (int hop = 0; hop < 48 && pos >= 0x100 && pos < LKPI_HOST_CFG_LIMIT; hop++) {
		u32 hdr = 0;

		if (pci_read_config_dword(pdev, pos, &hdr))
			return 0;
		if (hdr == 0 || hdr == 0xffffffffu)
			return 0;
		if ((hdr & 0xffffu) == (u32)cap)
			return pos;
		pos = (u16)((hdr >> 20) & 0xffcu);
	}
	return 0;
}

static int pcie_cap_pos(struct pci_dev *pdev)
{
	static int cached = -1;

	if (cached < 0)
		cached = pci_find_capability(pdev, PCI_CAP_ID_EXP);
	return cached;
}

int pcie_capability_read_word(struct pci_dev *pdev, int pos, u16 *val)
{
	int base = pcie_cap_pos(pdev);

	*val = 0;
	if (base <= 0)
		return -EINVAL;
	return pci_read_config_word(pdev, base + pos, val);
}

int pcie_capability_read_dword(struct pci_dev *pdev, int pos, u32 *val)
{
	int base = pcie_cap_pos(pdev);

	*val = 0;
	if (base <= 0)
		return -EINVAL;
	return pci_read_config_dword(pdev, base + pos, val);
}

int pcie_capability_write_word(struct pci_dev *pdev, int pos, u16 val)
{
	int base = pcie_cap_pos(pdev);

	if (base <= 0)
		return -EINVAL;
	return pci_write_config_word(pdev, base + pos, val);
}

int pcie_capability_clear_and_set_word(struct pci_dev *pdev, int pos, u16 clear, u16 set)
{
	u16 v = 0;
	int rc = pcie_capability_read_word(pdev, pos, &v);

	if (rc)
		return rc;
	v = (u16)((v & ~clear) | set);
	return pcie_capability_write_word(pdev, pos, v);
}

int pci_enable_device(struct pci_dev *pdev)
{
	u16 cmd = 0;
	int rc;

	rc = pci_read_config_word(pdev, PCI_COMMAND, &cmd);
	if (rc)
		return rc;
	if (!(cmd & PCI_COMMAND_MEMORY)) {
		printk(KERN_ERR "pci: memory decode is OFF (command 0x%04x) — the kext enables it in start(); "
		    "the runtime may not write the command register\n", cmd);
		return -EIO;
	}
	return 0;
}

void pci_disable_device(struct pci_dev *pdev)
{

	pci_clear_master(pdev);
}

void pci_set_master(struct pci_dev *pdev)
{
	int32_t kr = lkpi_host_bus_lead(1);

	(void)pdev;

	if (kr != 0)
		printk(KERN_ERR "pci: enabling bus mastering failed: %s\n", lkpi_host_kr_str(kr));
}

void pci_clear_master(struct pci_dev *pdev)
{
	int32_t kr = lkpi_host_bus_lead(0);

	(void)pdev;
	if (kr != 0)
		printk(KERN_ERR "pci: disabling bus mastering failed: %s\n", lkpi_host_kr_str(kr));
}

int pci_request_regions(struct pci_dev *pdev, const char *name)
{

	(void)pdev;
	(void)name;
	return 0;
}

void pci_release_regions(struct pci_dev *pdev)
{
	(void)pdev;
}

u64 pci_resource_len(const struct pci_dev *pdev, int bar)
{
	(void)pdev;

	if (bar == 0)
		return g_lkpi.bar0_len;
	if (bar != 2)
		return 0;
	return g_lkpi.bar2_len;
}

void __iomem *pci_iomap(struct pci_dev *pdev, int bar, unsigned long maxlen)
{
	(void)pdev;
	if (bar == 0) {
		if (!g_lkpi.bar0) {
			printk(KERN_ERR "pci: pci_iomap of BAR 0 — this bridge personality does not expose BAR 0\n");
			return NULL;
		}
		lkpi_mmio_set_base(g_lkpi.bar0, (size_t)g_lkpi.bar0_len);
		return g_lkpi.bar0;
	}
	if (bar != 2) {
		printk(KERN_ERR "pci: pci_iomap of BAR %d — only BAR 2 and, when exposed, BAR 0 are mapped by the bridge\n", bar);
		return NULL;
	}
	if (!g_lkpi.bar2) {
		printk(KERN_ERR "pci: pci_iomap before the bridge was opened\n");
		return NULL;
	}
	if (maxlen && maxlen < g_lkpi.bar2_len)
		printk(KERN_WARNING "pci: BAR 2 is %llu bytes; the caller asked for %lu\n",
		       (unsigned long long)g_lkpi.bar2_len, maxlen);

	lkpi_mmio_set_base(g_lkpi.bar2, (size_t)g_lkpi.bar2_len);
	return g_lkpi.bar2;
}

void pci_iounmap(struct pci_dev *pdev, void __iomem *addr)
{

	(void)pdev;
	(void)addr;
}

int pci_alloc_irq_vectors(struct pci_dev *pdev, unsigned int min_vecs, unsigned int max_vecs, unsigned int flags)
{
	u64 info[LKPI_HOST_INFO_N];
	int32_t kr;

	if (!(flags & (PCI_IRQ_MSI | PCI_IRQ_MSIX))) {
		printk(KERN_ERR "pci: only MSI is available (flags 0x%x asked for INTx alone)\n", flags);
		return -ENOSPC;
	}
	kr = lkpi_host_bridge_info(info, LKPI_HOST_INFO_N);
	if (kr != 0) {
		printk(KERN_ERR "pci: cannot read the bridge info: %s\n", lkpi_host_kr_str(kr));
		return -EIO;
	}
	if (info[LKPI_HOST_INFO_MSI_INDEX] == LKPI_HOST_MSI_NONE) {

		printk(KERN_ERR "pci: the bridge has no MSI vector for this device\n");
		return -ENOSPC;
	}
	if (min_vecs > 1) {
		printk(KERN_ERR "pci: %u vectors requested; the bridge forwards exactly 1\n", min_vecs);
		return -ENOSPC;
	}
	(void)max_vecs;
	g_lkpi.vectors = 1;
	pdev->irq = IRQ_TOKEN;
	return 1;
}

void pci_free_irq_vectors(struct pci_dev *pdev)
{
	(void)pdev;
	g_lkpi.vectors = 0;
}

int pci_irq_vector(struct pci_dev *pdev, unsigned int nr)
{
	(void)pdev;
	if (nr != 0)
		return -EINVAL;
	return (int)IRQ_TOKEN;
}

unsigned long lkpi_irq_counts(unsigned long *spurious)
{
	if (spurious)
		*spurious = g_lkpi.spurious;
	return g_lkpi.handled;
}

static void *irq_thread(void *arg)
{
	struct lkpi_pci *p = (struct lkpi_pci *)arg;

	p->irq_tid = lkpi_host_self();
	while (__atomic_load_n(&p->irq_run, __ATOMIC_ACQUIRE)) {
		u64 count = p->msi_seen;
		int32_t kr = lkpi_host_irq_wait(p->msi_seen, 200, &count);

		if (!__atomic_load_n(&p->irq_run, __ATOMIC_ACQUIRE))
			break;
		if (kr != 0) {

			printk(KERN_ERR "pci: MSI wait failed: %s\n", lkpi_host_kr_str(kr));
			lkpi_host_sleep_ns(100ull * NSEC_PER_MSEC);
			continue;
		}
		if (count == p->msi_seen) {
			p->spurious++;
			continue;
		}
		p->msi_seen = count;
		__atomic_store_n(&p->in_handler, 1, __ATOMIC_RELEASE);
		{
			irqreturn_t r = IRQ_NONE;

			if (p->handler)
				r = p->handler((int)IRQ_TOKEN, p->dev_id);

			if (r == IRQ_WAKE_THREAD && p->thread_fn)
				p->thread_fn((int)IRQ_TOKEN, p->dev_id);
			if (r != IRQ_NONE)
				p->handled++;
		}
		__atomic_store_n(&p->in_handler, 0, __ATOMIC_RELEASE);
		lkpi_waitq_wake(&p->irq_idle);
	}
	return NULL;
}

int devm_request_threaded_irq(struct device *dev, unsigned int irq, irq_handler_t handler, irq_handler_t thread_fn,
			      unsigned long flags, const char *name, void *dev_id)
{
	int32_t kr;

	(void)dev;
	(void)flags;
	if (irq != IRQ_TOKEN)
		printk(KERN_WARNING "pci: request_irq for irq %u; this process has only %u\n", irq, IRQ_TOKEN);
	if (g_lkpi.irq_started) {
		printk(KERN_ERR "pci: an IRQ handler is already installed (%s)\n", g_lkpi.irq_name);
		return -EBUSY;
	}
	if (!handler && !thread_fn)
		return -EINVAL;
	g_lkpi.handler = handler;
	g_lkpi.thread_fn = thread_fn;
	g_lkpi.dev_id = dev_id;
	lkpi_snprintf(g_lkpi.irq_name, sizeof(g_lkpi.irq_name), "%s", name ? name : "rtw89");
	lkpi_waitq_init(&g_lkpi.irq_idle);
	g_lkpi.msi_seen = 0;
	__atomic_store_n(&g_lkpi.irq_run, 1, __ATOMIC_RELEASE);
	if (lkpi_host_thread_start(irq_thread, &g_lkpi, "rtw89-irq", &g_lkpi.irq_handle) != 0) {
		__atomic_store_n(&g_lkpi.irq_run, 0, __ATOMIC_RELEASE);
		printk(KERN_ERR "pci: the IRQ thread would not start\n");
		return -EAGAIN;
	}
	g_lkpi.irq_started = 1;

	kr = lkpi_host_irq_arm(1);
	if (kr != 0) {
		printk(KERN_ERR "pci: arming the MSI failed: %s\n", lkpi_host_kr_str(kr));
		devm_free_irq(dev, irq, dev_id);
		return -EIO;
	}
	return 0;
}

void devm_free_irq(struct device *dev, unsigned int irq, void *dev_id)
{
	(void)dev;
	(void)irq;
	(void)dev_id;
	if (!g_lkpi.irq_started)
		return;

	lkpi_host_irq_arm(0);
	__atomic_store_n(&g_lkpi.irq_run, 0, __ATOMIC_RELEASE);
	lkpi_host_thread_join(g_lkpi.irq_handle);
	g_lkpi.irq_handle = 0;
	g_lkpi.irq_started = 0;
	g_lkpi.handler = NULL;
	g_lkpi.thread_fn = NULL;
	g_lkpi.dev_id = NULL;
}

void lkpi_irq_stop_all(void)
{
	devm_free_irq(NULL, IRQ_TOKEN, NULL);
}

void synchronize_irq(unsigned int irq)
{
	u64 start = lkpi_host_mono_ns();
	bool warned = false;

	(void)irq;
	if (!g_lkpi.irq_started)
		return;
	if (g_lkpi.irq_tid == lkpi_host_self()) {

		lkpi_warn(__FILE__, __LINE__, "synchronize_irq from the IRQ thread", "%s", "not waiting");
		return;
	}
	for (;;) {
		u64 gen = lkpi_waitq_gen(&g_lkpi.irq_idle);

		if (!__atomic_load_n(&g_lkpi.in_handler, __ATOMIC_ACQUIRE))
			return;

		if (!warned && lkpi_host_mono_ns() - start > NSEC_PER_SEC) {
			printk(KERN_WARNING "pci: synchronize_irq has waited 1 s for %s\n", g_lkpi.irq_name);
			warned = true;
		}
		lkpi_waitq_wait(&g_lkpi.irq_idle, gen, 50);
	}
}

static bool id_matches(const struct pci_device_id *id, u16 vendor, u16 device, u16 svid, u16 sdid)
{
	if (id->vendor != PCI_ANY_ID && id->vendor != vendor)
		return false;
	if (id->device != PCI_ANY_ID && id->device != device)
		return false;
	if (id->subvendor != PCI_ANY_ID && id->subvendor != svid)
		return false;
	if (id->subdevice != PCI_ANY_ID && id->subdevice != sdid)
		return false;
	return true;
}

int lkpi_rt_probe(void)
{
	u64 info[LKPI_HOST_INFO_N];
	u64 abi3_flags = 0;
	int32_t kr;
	u32 cfgid;
	u16 vendor, device, svid = 0, sdid = 0;
	u8 rev = 0;
	char devname[32];
	const struct pci_device_id *match = NULL;
	struct pci_driver *drv = NULL;
	int rc;

	if (driver_count == 0) {

		printk(KERN_ERR "pci: no PCI driver registered — module_pci_driver() never ran\n");
		return -ENODEV;
	}

	lkpi_wq_boot();

	kr = lkpi_host_bridge_open();
	if (kr != 0) {
		printk(KERN_ERR "pci: cannot open RTW89Bridge: %s\n", lkpi_host_kr_str(kr));
		return -ENODEV;
	}
	kr = lkpi_host_bridge_info(info, LKPI_HOST_INFO_N);
	if (kr != 0) {
		printk(KERN_ERR "pci: cannot read the bridge info: %s\n", lkpi_host_kr_str(kr));
		lkpi_host_bridge_close();
		return -EIO;
	}
	if (info[LKPI_HOST_INFO_ABI] != LKPI_HOST_ABI_VERSION) {

		printk(KERN_ERR "pci: bridge ABI %llu, this build expects %u — refusing\n",
		       (unsigned long long)info[LKPI_HOST_INFO_ABI], LKPI_HOST_ABI_VERSION);
		lkpi_host_bridge_close();
		return -EPROTO;
	}
	/* ABI 3 (BAR 0): this daemon needs a kext that answers it. A kext without it is refused with its own message; the
	 * reverse (an ABI 2 daemon on an ABI 3 kext) never gets here, because the kext still reports ABI 2 on RTWB_SEL_INFO. */
	if (!lkpi_host_bridge_abi3(&abi3_flags)) {
		printk(KERN_ERR "pci: bridge kext speaks ABI 2 (no BAR 0 support), this build needs ABI %u — refusing; "
		       "install the matching RTW89Bridge kext\n", LKPI_HOST_ABI_VERSION_BAR0);
		lkpi_host_bridge_close();
		return -EPROTO;
	}
	cfgid = (u32)info[LKPI_HOST_INFO_CONFIG_ID];
	vendor = (u16)(cfgid & 0xffffu);
	device = (u16)(cfgid >> 16);
	g_lkpi.bar2 = lkpi_host_bridge_bar2(&g_lkpi.bar2_len);
	g_lkpi.bar0 = lkpi_host_bridge_bar0(&g_lkpi.bar0_len);
	if ((!g_lkpi.bar2 || g_lkpi.bar2_len == 0) &&
	    !((abi3_flags & LKPI_HOST_INFO2_F_BAR2_ABSENT) && g_lkpi.bar0 && g_lkpi.bar0_len)) {
		printk(KERN_ERR "pci: the bridge reported no BAR 2 mapping\n");
		lkpi_host_bridge_close();
		return -ENXIO;
	}

	lkpi_snprintf(devname, sizeof(devname), "%04x:%04x", vendor, device);
	lkpi_dev_attach(&g_pdev.dev, devname, "rtw89_pci");
	g_pdev.dev.dma_mask = &dma_mask_store;
	g_pdev.dev.coherent_dma_mask = dma_mask_store;
	g_pdev.vendor = vendor;
	g_pdev.device = device;
	g_pdev.dma_mask = dma_mask_store;
	g_pdev.irq = IRQ_TOKEN;
	g_pdev.lkpi = &g_lkpi;

	(void)pci_read_config_word(&g_pdev, PCI_SUBSYSTEM_VENDOR_ID, &svid);
	(void)pci_read_config_word(&g_pdev, PCI_SUBSYSTEM_ID, &sdid);
	(void)pci_read_config_byte(&g_pdev, PCI_REVISION_ID, &rev);
	g_pdev.subsystem_vendor = svid;
	g_pdev.subsystem_device = sdid;
	g_pdev.revision = rev;

	for (unsigned i = 0; i < driver_count && !match; i++) {
		const struct pci_device_id *id = drivers[i]->id_table;

		for (; id && (id->vendor || id->device || id->subvendor || id->subdevice); id++)
			if (id_matches(id, vendor, device, svid, sdid)) {
				match = id;
				drv = drivers[i];
				break;
			}
	}
	if (!match) {

		printk(KERN_ERR "pci: %04x:%04x (subsys %04x:%04x rev %02x) matches none of the %u registered "
		       "drivers\n", vendor, device, svid, sdid, rev, driver_count);
		lkpi_host_bridge_close();
		return -ENODEV;
	}
	printk(KERN_INFO "pci: %s probing %04x:%04x (subsys %04x:%04x rev %02x), BAR2 %llu bytes\n",
	       drv->name ? drv->name : "rtw89_pci", vendor, device, svid, sdid, rev,
	       (unsigned long long)g_lkpi.bar2_len);
	lkpi_dev_attach(&g_pdev.dev, devname, drv->name ? drv->name : "rtw89_pci");

	lkpi_params_apply();

	rc = drv->probe(&g_pdev, match);
	if (rc) {
		printk(KERN_ERR "pci: %s probe failed: %pe\n", drv->name ? drv->name : "rtw89_pci",
		       (void *)(intptr_t)rc);
		lkpi_irq_stop_all();
		lkpi_host_bridge_close();
		return rc;
	}
	bound = drv;
	return 0;
}

void lkpi_rt_remove(void)
{
	if (bound && bound->remove)
		bound->remove(&g_pdev);
	bound = NULL;
	lkpi_irq_stop_all();
	lkpi_arena_teardown();
	lkpi_wq_shutdown();
	lkpi_host_bridge_close();
	g_lkpi.bar2 = NULL;
	g_lkpi.bar2_len = 0;
	g_lkpi.bar0 = NULL;
	g_lkpi.bar0_len = 0;
}
