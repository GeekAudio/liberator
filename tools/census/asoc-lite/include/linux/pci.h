/* ASoC-lite overlay: LinuxKPI's linux/pci.h, then Linux's pci_get_device(vendor, device, from). FreeBSD's <dev/pci/pcivar.h> (pulled in by
 * the header above) already owns the name with a different meaning: pci_get_device(device_t) reads a device's PCI id. Linux code means
 * the search, so after the include every use of the name takes the Linux shape; the FreeBSD accessor is not used by the sources censused. */
#include_next <linux/pci.h>
#ifndef NMX_PCI_GET_DEVICE
#define NMX_PCI_GET_DEVICE
struct pci_dev;
static inline struct pci_dev *nmx_pci_get_device(unsigned int vendor, unsigned int device, struct pci_dev *from)
{
	(void)vendor; (void)device; (void)from;
	return 0;
}
#undef pci_get_device
#define pci_get_device(vendor, device, from) nmx_pci_get_device((vendor), (device), (from))
#endif
