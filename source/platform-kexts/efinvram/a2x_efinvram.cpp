/*
 * net.arm2x86.platform.EFINVRAM
 *
 * Replaces the /options registry entry with an IODTNVRAM subclass that stores
 * variables in UEFI NVRAM through the EFI runtime driver. IODTNVRAM::init and
 * ::start are deliberately not called (x86 take-over path in the base class).
 * Policy, naming, size limits and enumeration live in a2x_nvengine.h, which
 * has a userspace selftest.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IONVRAM.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSSerialize.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSCollectionIterator.h>
#include "a2x_efiruntime_if.h"
#include "a2x_nvengine.h"

extern "C" {
int csr_check(unsigned int mask);
extern task_t kernel_task;
task_t current_task(void);
}
#define A2X_CSR_ALLOW_UNRESTRICTED_NVRAM 0x40u

#define super IODTNVRAM

class A2XNVRAM : public IODTNVRAM
{
	OSDeclareDefaultStructors(A2XNVRAM)
	A2XEFIRuntime *_efi;
	IOLock        *_lock;
	a2x_nv         _nv;
	uint16_t      *_wname;     /* bounce buffers: EFI sees heap, never the stack */
	uint8_t       *_wdata;
	a2x_guid       _wguid;
	OSDictionary  *_cache;

	static uint64_t opGet(void *c, const uint16_t *n, const a2x_guid *g, uint32_t *a, uint64_t *s, void *d);
	static uint64_t opSet(void *c, const uint16_t *n, const a2x_guid *g, uint32_t a, uint64_t s, const void *d);
	static uint64_t opNext(void *c, uint64_t *nb, uint16_t *n, a2x_guid *g);
	static int entHas(void *c, const char *e);
	void fillCtx(a2x_ctx *cx) const;
	OSObject *objectFor(const char *key, const void *d, size_t len) const;
	int toBytes(OSObject *o, const char *key, uint8_t *out, size_t *len) const;
public:
	bool attachEFI(A2XEFIRuntime *efi);
	bool init(IORegistryEntry *old, const IORegistryPlane *plane) override;
	bool start(IOService *provider) override;
	void free() override;
	IOReturn sync(void) override { return kIOReturnSuccess; }
	void reload(void) override { }
	void registerNVRAMController(IONVRAMController *) override { }
	IOReturn getVarDict(OSSharedPtr<OSDictionary> &out) override;
	bool serializeProperties(OSSerialize *s) const override;
	OSDictionary *dictionaryWithProperties(void) const override;
	OSDictionary *fullVarDict(void) const;
	OSObject *copyProperty(const OSSymbol *k) const override;
	OSObject *copyProperty(const char *k) const override;
	OSObject *getProperty(const OSSymbol *k) const override;
	OSObject *getProperty(const char *k) const override;
	OSObject *tableGet(const char *k) const;
	bool setProperty(const OSSymbol *k, OSObject *o) override;
	void removeProperty(const OSSymbol *k) override;
	IOReturn setProperties(OSObject *p) override;
	IOReturn readXPRAM(IOByteCount, uint8_t *, IOByteCount) override { return kIOReturnUnsupported; }
	IOReturn writeXPRAM(IOByteCount, uint8_t *, IOByteCount) override { return kIOReturnUnsupported; }
	IOReturn readNVRAMProperty(IORegistryEntry *e, const OSSymbol **n, OSData **v) override;
	IOReturn writeNVRAMProperty(IORegistryEntry *e, const OSSymbol *n, OSData *v) override;
	OSDictionary *getNVRAMPartitions(void) override { return NULL; }
	IOReturn readNVRAMPartition(const OSSymbol *, IOByteCount, uint8_t *, IOByteCount) override { return kIOReturnUnsupported; }
	IOReturn writeNVRAMPartition(const OSSymbol *, IOByteCount, uint8_t *, IOByteCount) override { return kIOReturnUnsupported; }
	IOByteCount savePanicInfo(uint8_t *, IOByteCount) override { return 0; }
};

OSDefineMetaClassAndStructors(A2XNVRAM, IODTNVRAM)

/* ---- backend ops: copy through the heap bounce buffers, under the lock ---- */
uint64_t
A2XNVRAM::opGet(void *c, const uint16_t *n, const a2x_guid *g, uint32_t *a, uint64_t *s, void *d)
{
	A2XNVRAM *me = (A2XNVRAM *)c;
	uint64_t sz = *s > A2X_VAR_MAX ? A2X_VAR_MAX : *s, st;
	size_t nl = 0;
	while (n[nl]) { nl++; }
	memcpy(me->_wname, n, (nl + 1) * 2);
	me->_wguid = *g;
	st = me->_efi->efiGetVariable(me->_wname, &me->_wguid, a, &sz, me->_wdata);
	if (st == A2X_EFI_SUCCESS) { memcpy(d, me->_wdata, (size_t)sz); }
	*s = sz;
	return st;
}

uint64_t
A2XNVRAM::opSet(void *c, const uint16_t *n, const a2x_guid *g, uint32_t a, uint64_t s, const void *d)
{
	A2XNVRAM *me = (A2XNVRAM *)c;
	size_t nl = 0;
	if (s > A2X_VAR_MAX) { return A2X_EFI_INVALID_PARAMETER; }
	while (n[nl]) { nl++; }
	memcpy(me->_wname, n, (nl + 1) * 2);
	me->_wguid = *g;
	if (s) { memcpy(me->_wdata, d, (size_t)s); }
	return me->_efi->efiSetVariable(me->_wname, &me->_wguid, s ? a : 0, s, me->_wdata);
}

uint64_t
A2XNVRAM::opNext(void *c, uint64_t *nb, uint16_t *n, a2x_guid *g)
{
	A2XNVRAM *me = (A2XNVRAM *)c;
	uint64_t b = *nb, st;
	if (b > (A2X_NAME_MAX + 2) * 2) { b = (A2X_NAME_MAX + 2) * 2; }
	memcpy(me->_wname, n, b);
	me->_wguid = *g;
	st = me->_efi->efiNextName(&b, me->_wname, &me->_wguid);
	if (st == A2X_EFI_SUCCESS) { memcpy(n, me->_wname, (size_t)b); *g = me->_wguid; }
	*nb = b;
	return st;
}

int
A2XNVRAM::entHas(void *, const char *e)
{
	OSObject *o = IOUserClient::copyClientEntitlement(current_task(), e);
	if (!o) { return 0; }
	int yes = (o == kOSBooleanTrue);
	o->release();
	return yes;
}

void
A2XNVRAM::fillCtx(a2x_ctx *cx) const
{
	memset(cx, 0, sizeof(*cx));
	cx->kernel = (current_task() == kernel_task);
	cx->admin = cx->kernel || (IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) == kIOReturnSuccess);
	cx->nvram_restricted = (csr_check(A2X_CSR_ALLOW_UNRESTRICTED_NVRAM) != 0);
	cx->has_ent = entHas;
}

/* ---- lifecycle ---- */
bool
A2XNVRAM::attachEFI(A2XEFIRuntime *efi)
{
	_efi = efi;
	return true;
}

bool
A2XNVRAM::init(IORegistryEntry *old, const IORegistryPlane *plane)
{
	/* not super::init: IODTNVRAM::init clears x86Device and expects a controller */
	if (!IOService::init(old, plane)) { return false; }
	_lock = IOLockAlloc();
	_wname = (uint16_t *)IOMallocData((A2X_NAME_MAX + 2) * 2);
	_wdata = (uint8_t *)IOMallocData(A2X_VAR_MAX);
	_cache = OSDictionary::withCapacity(16);
	if (!_lock || !_wname || !_wdata || !_cache) { return false; }
	_nv.ops.get = opGet; _nv.ops.set = opSet; _nv.ops.next = opNext; _nv.ops.ctx = this;
	return true;
}

bool
A2XNVRAM::start(IOService *provider)
{
	/* not super::start: x86Device stays true so the base class does nothing */
	if (!IOService::start(provider)) { return false; }
	registerService();
	/*
	 * x86: the platform publishes IOPlatformUUID (from /efi/platform system-id) and IONVRAM when the
	 * NVRAM controller registers. The kernel bootstrap thread waits on IOPlatformUUID before BSD init,
	 * and 32 boot kexts wait on IOBSD after it; publishing IONVRAM alone left all of them waiting.
	 * The controller argument is not read by IOPlatformExpert::registerNVRAMController.
	 */
	IOPlatformExpert *pe = getPlatform();   /* already typed: no IOPlatformExpert::metaClass import needed */
	if (pe) {
		pe->registerNVRAMController(NULL);
	} else {
		IOLog("A2XNVRAM: no platform expert; publishing IONVRAM only\n");
		IOService::publishResource("IONVRAM", this);
	}
	{
		OSObject *u = pe && pe->getProvider() ? pe->getProvider()->getProperty(kIOPlatformUUIDKey) : NULL;
		OSString *us = OSDynamicCast(OSString, u);
		IOLog("A2XNVRAM: IOPlatformUUID %s\n", us ? us->getCStringNoCopy() : "MISSING (no /efi/platform system-id?)");
	}
	return true;
}

void
A2XNVRAM::free()
{
	if (_lock) { IOLockFree(_lock); _lock = NULL; }
	if (_wname) { IOFreeData(_wname, (A2X_NAME_MAX + 2) * 2); _wname = NULL; }
	if (_wdata) { IOFreeData(_wdata, A2X_VAR_MAX); _wdata = NULL; }
	OSSafeReleaseNULL(_cache);
	IOService::free();
}

/* ---- value conversion ---- */
OSObject *
A2XNVRAM::objectFor(const char *key, const void *d, size_t len) const
{
	a2x_guid g; const char *nm;
	a2x_var_parse(key, &g, &nm);
	switch (a2x_type_of(nm)) {
	case A2X_T_STRING: {
		char *tmp = (char *)IOMallocData(len + 1);
		OSString *s;
		if (!tmp) { return NULL; }
		memcpy(tmp, d, len); tmp[len] = 0;
		s = OSString::withCString(tmp);
		IOFreeData(tmp, len + 1);
		return s;
	}
	case A2X_T_BOOL:
		if ((len == 4 && !memcmp(d, "true", 4)) || (len == 1 && ((const uint8_t *)d)[0] == 1)) {
			kOSBooleanTrue->retain(); return kOSBooleanTrue;
		}
		kOSBooleanFalse->retain(); return kOSBooleanFalse;
	default:
		return OSData::withBytes(d, (unsigned)len);
	}
}

int
A2XNVRAM::toBytes(OSObject *o, const char *, uint8_t *out, size_t *len) const
{
	OSString *s; OSData *d; OSBoolean *b; OSNumber *n;
	if ((s = OSDynamicCast(OSString, o))) {
		size_t l = s->getLength(); if (l > A2X_VAR_MAX) { return 7; }
		memcpy(out, s->getCStringNoCopy(), l); *len = l; return 0;
	}
	if ((d = OSDynamicCast(OSData, o))) {
		size_t l = d->getLength(); if (l > A2X_VAR_MAX) { return 7; }
		memcpy(out, d->getBytesNoCopy(), l); *len = l; return 0;
	}
	if ((b = OSDynamicCast(OSBoolean, o))) {
		const char *t = b == kOSBooleanTrue ? "true" : "false";
		*len = strlen(t); memcpy(out, t, *len); return 0;
	}
	if ((n = OSDynamicCast(OSNumber, o))) {
		uint64_t v = n->unsigned64BitValue(); unsigned nb = n->numberOfBytes();
		if (nb > 8) { nb = 8; }
		memcpy(out, &v, nb); *len = nb; return 0;
	}
	return 22;
}

/* ---- property surface ---- */
/* Registry keys that are never firmware variables. IOKit matching reads properties such as
 * exclave-assigned and BSD Name off every service it compares, this one included, and each
 * read used to become a firmware GetVariable call of up to a few milliseconds. A program that
 * searches the registry often (Control Center) spent about a tenth of its kernel time here.
 * No state is kept: these names simply go straight to the property table. */
static bool
registryOnlyKey(const char *k)
{
	return (k[0] == 0x49 && k[1] == 0x4f) || strcmp(k, "exclave-assigned") == 0
	    || strcmp(k, "BSD Name") == 0 || strcmp(k, "ane-type") == 0;
}

OSObject *
A2XNVRAM::copyProperty(const char *key) const
{
	a2x_ctx cx; size_t len = A2X_VAR_MAX; int rc;
	uint8_t *buf;
	OSObject *o = NULL;
	if (registryOnlyKey(key)) { if ((o = tableGet(key))) { o->retain(); } return o; }
	buf = (uint8_t *)IOMallocData(A2X_VAR_MAX);
	if (!buf || !_efi) { if (buf) IOFreeData(buf, A2X_VAR_MAX); return NULL; }
	fillCtx(&cx);
	IOLockLock(_lock);
	rc = a2x_nv_get((a2x_nv *)&_nv, key, &cx, buf, &len);
	IOLockUnlock(_lock);
	if (rc == 0) { o = objectFor(key, buf, len); }
	IOFreeData(buf, A2X_VAR_MAX);
	if (!o && (o = tableGet(key))) { o->retain(); }
	return o;
}

OSObject *
A2XNVRAM::tableGet(const char *key) const
{
	/* qualified call: IORegistryEntry's own implementation, a locked property-table lookup */
	const OSSymbol *sym = OSSymbol::withCString(key);
	OSObject *o = sym ? IORegistryEntry::getProperty(sym) : NULL;
	OSSafeReleaseNULL(sym);
	return o;
}

OSObject *A2XNVRAM::copyProperty(const OSSymbol *k) const { return copyProperty(k->getCStringNoCopy()); }

OSObject *
A2XNVRAM::getProperty(const char *key) const
{
	/* getProperty returns an unretained pointer: park the copy in a cache dictionary */
	OSObject *o = copyProperty(key);
	/* Not an EFI variable: read the plain property table. IOService::getProperty(const char *)
	 * dispatches back to our getProperty(const OSSymbol *) and recursed until the stack overflowed. */
	if (!o) { return tableGet(key); }
	IOLockLock(_lock);
	_cache->setObject(key, o);
	IOLockUnlock(_lock);
	o->release();
	return o;          /* still alive: the cache holds it */
}

OSObject *A2XNVRAM::getProperty(const OSSymbol *k) const { return getProperty(k->getCStringNoCopy()); }

bool
A2XNVRAM::setProperty(const OSSymbol *k, OSObject *o)
{
	a2x_ctx cx; size_t len = 0; int rc;
	uint8_t *buf = (uint8_t *)IOMallocData(A2X_VAR_MAX);
	if (!buf || !_efi) { if (buf) IOFreeData(buf, A2X_VAR_MAX); return false; }
	fillCtx(&cx);
	rc = toBytes(o, k->getCStringNoCopy(), buf, &len);
	if (rc == 0) {
		IOLockLock(_lock);
		rc = a2x_nv_set(&_nv, k->getCStringNoCopy(), &cx, buf, len);
		IOLockUnlock(_lock);
	}
	IOFreeData(buf, A2X_VAR_MAX);
	return rc == 0;
}

void
A2XNVRAM::removeProperty(const OSSymbol *k)
{
	a2x_ctx cx;
	if (!_efi) { return; }
	fillCtx(&cx);
	IOLockLock(_lock);
	a2x_nv_set(&_nv, k->getCStringNoCopy(), &cx, "", 0);
	IOLockUnlock(_lock);
}

IOReturn
A2XNVRAM::getVarDict(OSSharedPtr<OSDictionary> &out)
{
	OSDictionary *d = fullVarDict();
	out.reset(d, OSNoRetain);
	return d ? kIOReturnSuccess : kIOReturnNoMemory;
}

/*
 * IOService::_copyPropertiesForMatching calls dictionaryWithProperties for every service a match pass visits, with
 * the registry's matching lock held. Enumerating and reading every firmware variable there (each a firmware call)
 * made each broad user-space lookup cost the whole variable store, and the lookups at startup queued behind each
 * other (77 s of lock hold in one boot; gethostuuid callers waited up to 9.5 s each). Matching only needs the
 * registry's own table. Readers of the variables come through serializeProperties, copyProperty and getVarDict,
 * which use fullVarDict.
 */
OSDictionary *
A2XNVRAM::dictionaryWithProperties(void) const
{
	return IORegistryEntry::dictionaryWithProperties();
}

OSDictionary *
A2XNVRAM::fullVarDict(void) const
{
	/* collect keys under the lock, then read each value (each read re-takes it) */
	OSDictionary *d = OSDictionary::withCapacity(32);
	a2x_ctx cx; OSArray *names = OSArray::withCapacity(32);
	if (!d || !names || !_efi) { OSSafeReleaseNULL(names); return d; }
	fillCtx(&cx);
	struct cbctx { OSArray *a; } cc = { names };
	IOLockLock(_lock);
	a2x_nv_enum((a2x_nv *)&_nv, &cx, [](void *c, const char *k) -> int {
		OSString *s = OSString::withCString(k);
		if (s) { ((cbctx *)c)->a->setObject(s); s->release(); }
		return 0;
	}, &cc, 512);
	IOLockUnlock(_lock);
	for (unsigned i = 0; i < names->getCount(); i++) {
		OSString *s = (OSString *)names->getObject(i);
		OSObject *v = copyProperty(s->getCStringNoCopy());
		if (v) { d->setObject(s, v); v->release(); }
	}
	names->release();
	return d;
}

bool
A2XNVRAM::serializeProperties(OSSerialize *s) const
{
	OSDictionary *d = fullVarDict();
	bool ok = d ? d->serialize(s) : false;
	OSSafeReleaseNULL(d);
	return ok;
}

IOReturn
A2XNVRAM::setProperties(OSObject *props)
{
	OSDictionary *d = OSDynamicCast(OSDictionary, props);
	OSCollectionIterator *it; OSObject *k; IOReturn ret = kIOReturnSuccess;
	if (!d) { return kIOReturnBadArgument; }
	it = OSCollectionIterator::withCollection(d);
	if (!it) { return kIOReturnNoMemory; }
	while ((k = it->getNextObject())) {
		const OSSymbol *sym = OSDynamicCast(OSSymbol, k);
		OSString *str = OSDynamicCast(OSString, k);
		OSObject *v;
		const char *kc = sym ? sym->getCStringNoCopy() : (str ? str->getCStringNoCopy() : NULL);
		if (!kc) { continue; }
		v = d->getObject(kc);
		if (!strcmp(kc, "IONVRAM-FORCESYNCNOW-PROPERTY") || !strcmp(kc, "IONVRAM-SYNCNOW-PROPERTY")) {
			continue;                          /* EFI writes are immediate */
		}
		if (!strcmp(kc, "IONVRAM-DELETE-PROPERTY")) {
			OSString *name = OSDynamicCast(OSString, v);
			if (name) {
				const OSSymbol *ns = OSSymbol::withString(name);
				if (ns) { removeProperty(ns); ns->release(); }
			}
			continue;
		}
		const OSSymbol *ks = OSSymbol::withCString(kc);
		if (!ks || !setProperty(ks, v)) { ret = kIOReturnNotPermitted; }
		if (ks) { ks->release(); }
	}
	it->release();
	return ret;
}

IOReturn
A2XNVRAM::readNVRAMProperty(IORegistryEntry *, const OSSymbol **name, OSData **value)
{
	OSObject *o = copyProperty(*name);
	OSData *d = OSDynamicCast(OSData, o);
	OSString *s = OSDynamicCast(OSString, o);
	IOReturn ret = kIOReturnNotFound;
	if (d) { d->retain(); *value = d; ret = kIOReturnSuccess; }
	else if (s) { *value = OSData::withBytes(s->getCStringNoCopy(), s->getLength()); ret = *value ? kIOReturnSuccess : kIOReturnNoMemory; }
	OSSafeReleaseNULL(o);
	return ret;
}

IOReturn
A2XNVRAM::writeNVRAMProperty(IORegistryEntry *, const OSSymbol *name, OSData *value)
{
	return setProperty(name, value) ? kIOReturnSuccess : kIOReturnNotPermitted;
}

/* ---- launcher: matches on the efi-runtime resource, builds /options ---- */
class A2XNVRAMLauncher : public IOService
{
	OSDeclareDefaultStructors(A2XNVRAMLauncher)
public:
	bool start(IOService *provider) override;
};
OSDefineMetaClassAndStructors(A2XNVRAMLauncher, IOService)

bool
A2XNVRAMLauncher::start(IOService *provider)
{
	OSDictionary *match; OSObject *found; A2XEFIRuntime *efi;
	IORegistryEntry *old; A2XNVRAM *nv;
	if (!IOService::start(provider)) { return false; }
	/* guard: the base class layout must match the headers this was built with */
	if (IODTNVRAM::gMetaClass.getClassSize() != sizeof(IODTNVRAM)) {
		IOLog("A2XNVRAM: IODTNVRAM size %u != built-against %lu, refusing\n",
		    (unsigned)IODTNVRAM::gMetaClass.getClassSize(), (unsigned long)sizeof(IODTNVRAM));
		return false;
	}
	match = IOService::serviceMatching("A2XEFIRuntime");
	found = match ? IOService::waitForMatchingService(match, 10ULL * 1000 * 1000 * 1000) : NULL;
	OSSafeReleaseNULL(match);
	efi = (A2XEFIRuntime *)found;
	if (!efi) { IOLog("A2XNVRAM: no EFI runtime service\n"); return false; }
	old = IORegistryEntry::fromPath("/options", gIODTPlane);
	if (!old) {
		IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
		old = new IORegistryEntry;
		if (!old || !root || !old->init() || !old->attachToParent(root, gIODTPlane)) {
			OSSafeReleaseNULL(old); OSSafeReleaseNULL(root); efi->release(); return false;
		}
		old->setName("options");
		root->release();
	}
	nv = new A2XNVRAM;
	if (!nv || !nv->init(old, gIODTPlane) || !nv->attachEFI(efi) || !nv->attach(efi) || !nv->start(efi)) {
		IOLog("A2XNVRAM: bring-up failed\n");
		OSSafeReleaseNULL(nv); old->release(); efi->release();
		return false;
	}
	old->release();
	efi->release();
	return true;
}
