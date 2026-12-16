/*
 * pci.h
 * RTW89 for macOS
 *
 * struct pci_dev over RTW89Bridge: config space, BAR2, bus mastering, MSI and threaded IRQs.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_PCI_H
#define LKPI_PCI_H
#include <lkpi/types.h>
#include <lkpi/errno.h>
#include <lkpi/device.h>

#define PCI_ANY_ID (~0u)
#define PCI_VENDOR_ID_REALTEK 0x10ec
#define PCI_VENDOR_ID_INTEL 0x8086
#define PCI_VENDOR_ID_MEDIATEK 0x14c3
#define PCI_VENDOR_ID_ATHEROS 0x168c
#define PCI_VENDOR_ID_UBIQUITI 0x0777
#define PCI_VENDOR_ID_QCOM 0x17cb
#define PCI_VENDOR_ID_ASMEDIA 0x1b21
#define PCI_VENDOR_ID_SPACEMIT 0x201f
#define PCI_DEVICE_ID_SPACEMIT_K1 0x0001
#define PCI_DEVICE_ID_SPACEMIT_K3 0x0002

#define PCI_VENDOR_ID 0x00
#define PCI_DEVICE_ID 0x02
#define PCI_COMMAND 0x04
#define PCI_COMMAND_MEMORY 0x2
#define PCI_COMMAND_MASTER 0x4
#define PCI_COMMAND_INTX_DISABLE 0x400
#define PCI_STATUS 0x06
#define PCI_STATUS_CAP_LIST 0x10
#define PCI_REVISION_ID 0x08
#define PCI_SUBSYSTEM_VENDOR_ID 0x2c
#define PCI_SUBSYSTEM_ID 0x2e
#define PCI_CAPABILITY_LIST 0x34
#define PCI_CFG_SPACE_SIZE 256
#define PCI_CFG_SPACE_EXP_SIZE 4096
#define PCI_CAP_ID_EXP 0x10

#define PCI_EXP_FLAGS 0x02
#define PCI_EXP_DEVCTL 0x08
#define PCI_EXP_LNKCTL 0x10
#define PCI_EXP_LNKCTL_ASPM_L0S 0x0001
#define PCI_EXP_LNKCTL_ASPM_L1 0x0002
#define PCI_EXP_LNKCTL_ASPMC 0x0003
#define PCI_EXP_LNKCTL_CLKREQ_EN 0x0100
#define PCI_EXP_DEVCTL2 0x28
#define PCI_EXP_DEVCTL2_COMP_TMOUT_DIS 0x0010
#define PCI_EXP_DEVCTL2_LTR_EN 0x0400

#define PCI_EXT_CAP_ID_L1SS 0x1E
#define PCI_L1SS_CTL1 0x08
#define PCI_L1SS_CTL1_L1SS_MASK 0x0000000f

#define PCIBIOS_SUCCESSFUL 0x00
#define PCIBIOS_FUNC_NOT_SUPPORTED 0x81
#define PCIBIOS_DEVICE_NOT_FOUND 0x86
#define PCIBIOS_BAD_REGISTER_NUMBER 0x87
static inline int pcibios_err_to_errno(int err)
{
	if (err <= PCIBIOS_SUCCESSFUL)
		return err;
	switch (err) {
	case PCIBIOS_FUNC_NOT_SUPPORTED: return -ENOENT;
	case PCIBIOS_DEVICE_NOT_FOUND: return -ENODEV;
	case PCIBIOS_BAD_REGISTER_NUMBER: return -EFAULT;
	}
	return -ERANGE;
}

typedef int pci_power_t;
#define PCI_D0 ((pci_power_t)0)
#define PCI_D3hot ((pci_power_t)3)
#define PCI_D3cold ((pci_power_t)4)
#define PCI_VENDOR_ID_ITTIM 0x0b48
typedef unsigned int pci_channel_state_t;
enum { pci_channel_io_normal = 1, pci_channel_io_frozen = 2, pci_channel_io_perm_failure = 3 };
typedef unsigned int pci_ers_result_t;
enum {
	PCI_ERS_RESULT_NONE = 1,
	PCI_ERS_RESULT_CAN_RECOVER = 2,
	PCI_ERS_RESULT_NEED_RESET = 3,
	PCI_ERS_RESULT_DISCONNECT = 4,
	PCI_ERS_RESULT_RECOVERED = 5,
	PCI_ERS_RESULT_NO_AER_DRIVER = 6,
};

struct pci_dev;
struct pci_bus {
	unsigned char number;
	struct pci_dev *self;
};
struct lkpi_pci;
struct pci_dev {
	u8 msi_cap;
	struct device dev;
	struct pci_bus *bus;
	unsigned int devfn;
	unsigned short vendor;
	unsigned short device;
	unsigned short subsystem_vendor;
	unsigned short subsystem_device;
	u8 revision;
	unsigned int irq;
	u64 dma_mask;
	struct lkpi_pci *lkpi;
	void __iomem *iomap_tbl[6];	/* pcim_iomap_table(): one mapping per BAR */
};
#define to_pci_dev(d) container_of((d), struct pci_dev, dev)
static inline void *pci_get_drvdata(struct pci_dev *pdev) { return dev_get_drvdata(&pdev->dev); }
static inline void pci_set_drvdata(struct pci_dev *pdev, void *data) { dev_set_drvdata(&pdev->dev, data); }
static inline const char *pci_name(const struct pci_dev *pdev) { return lkpi_dev_name(&pdev->dev); }
static inline struct pci_dev *pci_upstream_bridge(struct pci_dev *pdev) { (void)pdev; return NULL; }
#define pci_info(pdev, fmt, ...) dev_info(&(pdev)->dev, fmt, ##__VA_ARGS__)
#define pci_warn(pdev, fmt, ...) dev_warn(&(pdev)->dev, fmt, ##__VA_ARGS__)
#define pci_err(pdev, fmt, ...) dev_err(&(pdev)->dev, fmt, ##__VA_ARGS__)
#define pci_dbg(pdev, fmt, ...) dev_dbg(&(pdev)->dev, fmt, ##__VA_ARGS__)

int pci_read_config_byte(const struct pci_dev *pdev, int where, u8 *val);
int pci_read_config_word(const struct pci_dev *pdev, int where, u16 *val);
int pci_read_config_dword(const struct pci_dev *pdev, int where, u32 *val);
int pci_write_config_byte(const struct pci_dev *pdev, int where, u8 val);
int pci_write_config_word(const struct pci_dev *pdev, int where, u16 val);
int pci_write_config_dword(const struct pci_dev *pdev, int where, u32 val);
int pci_clear_and_set_config_dword(const struct pci_dev *pdev, int pos, u32 clear, u32 set);
u8 pci_find_capability(struct pci_dev *pdev, int cap);
u16 pci_find_ext_capability(struct pci_dev *pdev, int cap);
int pcie_capability_read_word(struct pci_dev *pdev, int pos, u16 *val);
int pcie_capability_read_dword(struct pci_dev *pdev, int pos, u32 *val);
int pcie_capability_write_word(struct pci_dev *pdev, int pos, u16 val);
int pcie_capability_clear_and_set_word(struct pci_dev *pdev, int pos, u16 clear, u16 set);
#define pcie_capability_set_word(pdev, pos, set) pcie_capability_clear_and_set_word((pdev), (pos), 0, (set))
#define pcie_capability_clear_word(pdev, pos, clear) pcie_capability_clear_and_set_word((pdev), (pos), (clear), 0)

int pci_enable_device(struct pci_dev *pdev);
int pci_enable_device_mem(struct pci_dev *pdev);
int pci_save_state(struct pci_dev *pdev);
void pci_restore_state(struct pci_dev *pdev);
void __iomem *pcim_iomap_region(struct pci_dev *pdev, int bar, const char *name);
void pci_disable_device(struct pci_dev *pdev);
void pci_set_master(struct pci_dev *pdev);
void pci_clear_master(struct pci_dev *pdev);
int pci_request_regions(struct pci_dev *pdev, const char *name);
void pci_release_regions(struct pci_dev *pdev);
u64 pci_resource_len(const struct pci_dev *pdev, int bar);
void __iomem *pci_iomap(struct pci_dev *pdev, int bar, unsigned long maxlen);
/* managed (pcim_) forms: the daemon frees everything with the device, so these are the plain calls plus the BAR table mt76 indexes */
static inline int pcim_enable_device(struct pci_dev *pdev) { return pci_enable_device(pdev); }
static inline int pcim_iomap_regions(struct pci_dev *pdev, int mask, const char *name)
{
	int bar;

	(void)name;
	for (bar = 0; bar < 6; bar++) {
		if (!(mask & (1 << bar)))
			continue;
		pdev->iomap_tbl[bar] = pci_iomap(pdev, bar, 0);
		if (!pdev->iomap_tbl[bar])
			return -ENOMEM;
	}
	return 0;
}
static inline void __iomem *const *pcim_iomap_table(struct pci_dev *pdev) { return pdev->iomap_tbl; }
#define PCIE_LINK_STATE_L0S 0x1
#define PCIE_LINK_STATE_L1 0x2
#define PCIE_LINK_STATE_CLKPM 0x4
#define PCIE_LINK_STATE_L1_1 0x8
#define PCIE_LINK_STATE_L1_2 0x10
/* ASPM is left as the host set it: the daemon has no link control of its own to change */
static inline int pci_disable_link_state(struct pci_dev *pdev, int state) { (void)pdev; (void)state; return 0; }
void pci_iounmap(struct pci_dev *pdev, void __iomem *addr);

static inline int pci_enable_wake(struct pci_dev *pdev, pci_power_t state, bool enable)
{ (void)pdev; (void)state; return enable ? -EINVAL : 0; }

#define PCI_IRQ_INTX (1u << 0)
#define PCI_IRQ_MSI (1u << 1)
#define PCI_IRQ_MSIX (1u << 2)
#define PCI_IRQ_ALL_TYPES (PCI_IRQ_INTX | PCI_IRQ_MSI | PCI_IRQ_MSIX)

int pci_alloc_irq_vectors(struct pci_dev *pdev, unsigned int min_vecs, unsigned int max_vecs, unsigned int flags);
void pci_free_irq_vectors(struct pci_dev *pdev);
int pci_irq_vector(struct pci_dev *pdev, unsigned int nr);

typedef int irqreturn_t;
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define IRQ_WAKE_THREAD 2
#define IRQ_RETVAL(x) ((x) ? IRQ_HANDLED : IRQ_NONE)
#define IRQF_SHARED 0x00000080u
#define IRQF_ONESHOT 0x00002000u
typedef irqreturn_t (*irq_handler_t)(int irq, void *dev_id);

int devm_request_threaded_irq(struct device *dev, unsigned int irq, irq_handler_t handler, irq_handler_t thread_fn,
			      unsigned long flags, const char *name, void *dev_id);
void devm_free_irq(struct device *dev, unsigned int irq, void *dev_id);
#define request_threaded_irq(irq, h, t, f, n, d) devm_request_threaded_irq(NULL, (irq), (h), (t), (f), (n), (d))
#define free_irq(irq, d) devm_free_irq(NULL, (irq), (d))
#define devm_request_irq(dev, irq, h, f, n, d) devm_request_threaded_irq((dev), (irq), (h), NULL, (f), (n), (d))

void synchronize_irq(unsigned int irq);

struct pci_device_id {
	u32 vendor, device;
	u32 subvendor, subdevice;
	u32 class, class_mask;
	unsigned long driver_data;
};
#define PCI_DEVICE(vend, dev) .vendor = (vend), .device = (dev), .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
#define PCI_VDEVICE(vend, dev) .vendor = PCI_VENDOR_ID_##vend, .device = (dev), \
	.subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID, 0, 0

struct pci_error_handlers {
	pci_ers_result_t (*error_detected)(struct pci_dev *pdev, pci_channel_state_t state);
	pci_ers_result_t (*mmio_enabled)(struct pci_dev *pdev);
	pci_ers_result_t (*slot_reset)(struct pci_dev *pdev);
	void (*reset_prepare)(struct pci_dev *pdev);
	void (*reset_done)(struct pci_dev *pdev);
	void (*resume)(struct pci_dev *pdev);
};
struct pci_driver {
	const char *name;
	const struct pci_device_id *id_table;
	int (*probe)(struct pci_dev *pdev, const struct pci_device_id *id);
	void (*remove)(struct pci_dev *pdev);
	void (*shutdown)(struct pci_dev *pdev);
	const struct pci_error_handlers *err_handler;
	struct device_driver driver;
};

int lkpi_pci_register_driver(struct pci_driver *drv);
void lkpi_pci_unregister_driver(struct pci_driver *drv);
#define pci_register_driver lkpi_pci_register_driver
#define pci_unregister_driver lkpi_pci_unregister_driver
#define module_pci_driver(drv) \
	static void __attribute__((constructor)) __lkpi_register_##drv(void) { lkpi_pci_register_driver(&(drv)); }

#endif
