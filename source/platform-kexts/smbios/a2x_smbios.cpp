/*
 * net.arm2x86.platform.SMBIOS
 *
 * Reads the SMBIOS entry point and structure table that firmware left in
 * memory (DT /efi/configuration-table/<GUID>.table holds the entry point's
 * physical address), validates both, and publishes them as the "SMBIOS" and
 * "SMBIOS-EPS" properties plus the "SMBIOS" resource. Parsing and bounds
 * checks are in a2x_core.h, covered by the userspace selftest.
 */
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSNumber.h>
#include "a2x_core.h"

#define super IOService

class A2XSMBIOS : public IOService
{
	OSDeclareDefaultStructors(A2XSMBIOS)
	bool readPhys(uint64_t pa, void *buf, size_t len);
	bool tableAddress(const char *guidText, uint64_t *pa);
	void publishIdentity(const a2x_sm_info *info);
public:
	bool start(IOService *provider) override;
};
OSDefineMetaClassAndStructors(A2XSMBIOS, IOService)

bool
A2XSMBIOS::readPhys(uint64_t pa, void *buf, size_t len)
{
	IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress((IOPhysicalAddress)pa, len, kIODirectionOut);
	bool ok = false;
	if (md) {
		ok = (md->readBytes(0, buf, len) == len);
		md->release();
	}
	return ok;
}

bool
A2XSMBIOS::tableAddress(const char *guidText, uint64_t *pa)
{
	char path[128];
	IORegistryEntry *e;
	OSData *d;
	snprintf(path, sizeof(path), "/efi/configuration-table/%s", guidText);
	e = IORegistryEntry::fromPath(path, gIODTPlane);
	if (!e) { return false; }
	d = OSDynamicCast(OSData, e->getProperty("table"));
	if (d && d->getLength() == 8) {
		memcpy(pa, d->getBytesNoCopy(), 8);
	} else {
		d = NULL;
	}
	e->release();
	return d != NULL;
}

/* The platform root carries the Mac identity on a real Mac: AppleSMBIOS writes model / compatible / board-id /
 * serial there from SMBIOS type 1 and 2. Without it the kernel's ACPI default "ACPI" is what hw.model, System
 * Information and every model-gated framework see. Strings go in as NUL-terminated OSData like Apple's; the serial
 * also as the OSString IOPlatformSerialNumber. IOPlatformUUID is left as it is (keychains and iCloud key off it). */
void
A2XSMBIOS::publishIdentity(const a2x_sm_info *info)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	if (!root) { IOLog("A2XSMBIOS: no platform root - identity not published\n"); return; }
	struct { const char *key; const char *val; } kv[] = {
		{ "model", info->sys_product }, { "compatible", info->sys_product }, { "product-name", info->sys_product },
		{ "manufacturer", info->sys_mfr }, { "version", info->sys_version }, { "serial-number", info->sys_serial },
		{ "board-id", info->have2 ? info->brd_product : "" } };
	for (unsigned k = 0; k < sizeof(kv) / sizeof(kv[0]); k++) {
		if (!kv[k].val[0]) continue;
		OSData *d = OSData::withBytes(kv[k].val, (unsigned)strlen(kv[k].val) + 1);
		if (d) { root->setProperty(kv[k].key, d); d->release(); }
	}
	if (info->sys_serial[0]) {
		OSString *s = OSString::withCString(info->sys_serial);
		if (s) { root->setProperty("IOPlatformSerialNumber", s); s->release(); }
	}
	IOLog("A2XSMBIOS: platform identity %s (board %s)\n", info->sys_product, info->have2 ? info->brd_product : "-");
	root->release();
}

bool
A2XSMBIOS::start(IOService *provider)
{
	uint8_t eps[32];
	a2x_sm_eps e;
	uint64_t pa = 0;
	uint8_t *tbl;
	a2x_sm_info info;
	char g[37];
	int rc, nstruct;
	if (!super::start(provider)) { return false; }
	{
		/* Mac table first (OpenCore Custom mode), then the firmware's; SMBIOS3 before the 32-bit entry point */
		static const struct { const a2x_guid *g; int len; } order[] = {
			{ &A2X_GUID_OC_SMBIOS3, 24 }, { &A2X_GUID_OC_SMBIOS, 31 }, { &A2X_GUID_SMBIOS3, 24 }, { &A2X_GUID_SMBIOS, 31 } };
		int found = 0;
		for (unsigned k = 0; k < sizeof(order) / sizeof(order[0]) && !found; k++) {
			a2x_guid_format(order[k].g, g);
			pa = 0;
			if (tableAddress(g, &pa) && readPhys(pa, eps, order[k].len) && a2x_sm_eps_parse(eps, order[k].len, &e) == 0) {
				found = 1;
				IOLog("A2XSMBIOS: entry point from %s (%s)\n", g, k < 2 ? "OpenCore Mac table" : "firmware table");
			}
		}
		if (!found) {
			IOLog("A2XSMBIOS: no valid SMBIOS entry point\n");
			return false;
		}
	}
	(void)rc;
	tbl = (uint8_t *)IOMallocData(e.table_len);
	if (!tbl) { return false; }
	if (!readPhys(e.table_addr, tbl, e.table_len)) {
		IOLog("A2XSMBIOS: table read failed at %#llx\n", (unsigned long long)e.table_addr);
		IOFreeData(tbl, e.table_len);
		return false;
	}
	nstruct = a2x_sm_summarize(tbl, e.table_len, &info);
	/* a damaged table still publishes what parsed: a partial answer beats a missing one */
	if (nstruct < 0 && !info.have1) {
		IOLog("A2XSMBIOS: table unusable (%d)\n", nstruct);
		IOFreeData(tbl, e.table_len);
		return false;
	}
	{
		OSData *td = OSData::withBytes(tbl, e.table_len);
		OSData *ed = OSData::withBytes(eps, e.is3 ? 24 : 31);
		if (td) { setProperty("SMBIOS", td); td->release(); }
		if (ed) { setProperty("SMBIOS-EPS", ed); ed->release(); }
	}
	IOFreeData(tbl, e.table_len);
	if (info.have1) {
		setProperty("product-name", info.sys_product);
		setProperty("manufacturer", info.sys_mfr);
		publishIdentity(&info);
	}
	registerService();
	IOService::publishResource("SMBIOS", this);
	return true;
}
