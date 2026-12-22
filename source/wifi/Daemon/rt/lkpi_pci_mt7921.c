/*
 * lkpi_pci_mt7921.c
 * RTW89 for macOS
 *
 * The PCI calls the MediaTek mt7921 driver makes that the RTW89 driver never did: enabling memory decode,
 * saving and restoring config space, mapping a BAR by region, and the wakeup flag. Each is a thin wrapper over
 * the calls lkpi_pci.c already has, so the bridge needs no new interface. Kept in a file of its own so no
 * existing object changes.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

/* The first 64 dwords of config space are the standard header and the capability list pointer. One device is bound
 * at a time (lkpi_pci.c keeps a single struct pci_dev), so one saved copy is enough. */
#define CFG_SAVED_DWORDS 64

static u32 saved_cfg[CFG_SAVED_DWORDS];
static int saved_valid;

/* mt7921 only needs memory decode; pci_enable_device() already checks exactly that and never writes the command register. */
int pci_enable_device_mem(struct pci_dev *pdev)
{
	return pci_enable_device(pdev);
}

int pci_save_state(struct pci_dev *pdev)
{
	u32 tmp[CFG_SAVED_DWORDS];
	int i;

	for (i = 0; i < CFG_SAVED_DWORDS; i++) {
		int rc = pci_read_config_dword(pdev, i * 4, &tmp[i]);

		if (rc) {
			printk(KERN_ERR "pci: save_state could not read config dword %d\n", i);
			saved_valid = 0;
			return rc;
		}
	}
	for (i = 0; i < CFG_SAVED_DWORDS; i++)
		saved_cfg[i] = tmp[i];
	saved_valid = 1;
	return 0;
}

/* Writes back only the dwords that differ from the saved copy, highest first and the command register last, as Linux does.
 * The ID and BAR dwords that the bridge owns are left alone when they already match. Returns nothing, like Linux. */
void pci_restore_state(struct pci_dev *pdev)
{
	int i;

	if (!saved_valid) {
		printk(KERN_ERR "pci: restore_state without a saved state\n");
		return;
	}
	for (i = CFG_SAVED_DWORDS - 1; i >= 0; i--) {
		u32 now = 0;

		if (pci_read_config_dword(pdev, i * 4, &now))
			continue;
		if (now == saved_cfg[i])
			continue;
		(void)pci_write_config_dword(pdev, i * 4, saved_cfg[i]);
	}
}

/* Linux returns the mapping, or an error pointer. The bridge maps one BAR; pci_iomap() says which and refuses the rest. */
void __iomem *pcim_iomap_region(struct pci_dev *pdev, int bar, const char *name)
{
	void __iomem *p;
	int rc;

	if (bar < 0 || bar >= 6)
		return (void __iomem *)ERR_PTR(-EINVAL);
	rc = pci_request_regions(pdev, name);
	if (rc)
		return (void __iomem *)ERR_PTR(rc);
	p = pci_iomap(pdev, bar, 0);
	if (!p)
		return (void __iomem *)ERR_PTR(-ENOMEM);
	pdev->iomap_tbl[bar] = p;
	return p;
}

/* No wake-on-device in the daemon: device_set_wakeup_enable() is already a no-op, and so is this. */
int device_init_wakeup(struct device *dev, bool enable)
{
	return device_set_wakeup_enable(dev, enable);
}
