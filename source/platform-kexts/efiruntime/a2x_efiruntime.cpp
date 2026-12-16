/*
 * net.arm2x86.platform.EFIRuntime
 *
 * Calls UEFI runtime services (UEFI 2.10 section 8) through the kernel's own
 * trampoline into firmware. The kernel has already validated the tables and
 * switched them to virtual addresses; this driver re-validates the header and
 * CRC, serialises calls, and publishes the "efi-runtime" resource.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSSymbol.h>
#include "a2x_efiruntime_if.h"
#include "a2x_core.h"

struct a2x_pal_regs { uint64_t rcx, rdx, r8, r9, rax; };
extern "C" {
kern_return_t pal_efi_call_in_64bit_mode(uint64_t func, struct a2x_pal_regs *r,
    void *stack, size_t stack_size, uint64_t *status);
extern void *gPEEFIRuntimeServices;
}

#define super IOService

class A2XEFIRuntimeImpl : public A2XEFIRuntime
{
	OSDeclareDefaultStructors(A2XEFIRuntimeImpl)
	IOLock *_lock;
	uint8_t *_rt;
	uint64_t call(unsigned off, const uint64_t *args, unsigned argc);
public:
	bool start(IOService *provider) override;
	void free() override;
	uint64_t efiGetVariable(const uint16_t *name, const a2x_guid *g, uint32_t *attr, uint64_t *size, void *data) override;
	uint64_t efiSetVariable(const uint16_t *name, const a2x_guid *g, uint32_t attr, uint64_t size, const void *data) override;
	uint64_t efiNextName(uint64_t *namebytes, uint16_t *name, a2x_guid *g) override;
	uint64_t efiQueryInfo(uint32_t attr, uint64_t *maxstore, uint64_t *freestore, uint64_t *maxvar) override;
};

OSDefineMetaClassAndAbstractStructors(A2XEFIRuntime, IOService)
OSDefineMetaClassAndStructors(A2XEFIRuntimeImpl, A2XEFIRuntime)

bool
A2XEFIRuntimeImpl::start(IOService *provider)
{
	int rc;
	if (!super::start(provider)) {
		return false;
	}
	_rt = (uint8_t *)gPEEFIRuntimeServices;
	if (!_rt) {
		IOLog("A2XEFIRuntime: kernel has no runtime services table\n");
		return false;
	}
	rc = a2x_efi_table_check(_rt, A2X_EFI_RUNTIME_SIG, A2X_RT_MIN_SIZE);
	if (rc) {
		IOLog("A2XEFIRuntime: runtime table rejected (%d)\n", rc);
		return false;
	}
	_lock = IOLockAlloc();
	if (!_lock) {
		return false;
	}
	setProperty("EFIRuntimeRevision", (uint64_t)((a2x_efi_hdr *)_rt)->revision, 32);
	registerService();
	IOService::publishResource("efi-runtime", this);
	return true;
}

void
A2XEFIRuntimeImpl::free()
{
	if (_lock) {
		IOLockFree(_lock);
		_lock = NULL;
	}
	super::free();
}

uint64_t
A2XEFIRuntimeImpl::call(unsigned off, const uint64_t *args, unsigned argc)
{
	a2x_efi_frame f;
	struct a2x_pal_regs r;
	uint64_t fn, status = A2X_EFI_DEVICE_ERROR;
	if (!_rt || a2x_efi_frame_build(&f, args, argc)) {
		return A2X_EFI_INVALID_PARAMETER;
	}
	if (off + 8 > ((a2x_efi_hdr *)_rt)->header_size) {
		return A2X_EFI_UNSUPPORTED;   /* a service past the end of an EFI 1.10 table */
	}
	memcpy(&fn, _rt + off, 8);
	if (!fn) {
		return A2X_EFI_UNSUPPORTED;
	}
	r.rcx = f.rcx; r.rdx = f.rdx; r.r8 = f.r8; r.r9 = f.r9; r.rax = 0;
	IOLockLock(_lock);
	if (pal_efi_call_in_64bit_mode(fn, &r, f.stack, f.stack_size, &status) != KERN_SUCCESS) {
		status = A2X_EFI_DEVICE_ERROR;
	}
	IOLockUnlock(_lock);
	return status;
}

uint64_t
A2XEFIRuntimeImpl::efiGetVariable(const uint16_t *name, const a2x_guid *g, uint32_t *attr, uint64_t *size, void *data)
{
	uint64_t a[5] = { (uint64_t)name, (uint64_t)g, (uint64_t)attr, (uint64_t)size, (uint64_t)data };
	return call(A2X_RT_OFF_GETVARIABLE, a, 5);
}

uint64_t
A2XEFIRuntimeImpl::efiSetVariable(const uint16_t *name, const a2x_guid *g, uint32_t attr, uint64_t size, const void *data)
{
	uint64_t a[5] = { (uint64_t)name, (uint64_t)g, (uint64_t)attr, size, (uint64_t)data };
	return call(A2X_RT_OFF_SETVARIABLE, a, 5);
}

uint64_t
A2XEFIRuntimeImpl::efiNextName(uint64_t *namebytes, uint16_t *name, a2x_guid *g)
{
	uint64_t a[3] = { (uint64_t)namebytes, (uint64_t)name, (uint64_t)g };
	return call(A2X_RT_OFF_GETNEXTVARNAME, a, 3);
}

uint64_t
A2XEFIRuntimeImpl::efiQueryInfo(uint32_t attr, uint64_t *maxstore, uint64_t *freestore, uint64_t *maxvar)
{
	uint64_t a[4] = { (uint64_t)attr, (uint64_t)maxstore, (uint64_t)freestore, (uint64_t)maxvar };
	return call(A2X_RT_OFF_QUERYVARINFO, a, 4);
}
