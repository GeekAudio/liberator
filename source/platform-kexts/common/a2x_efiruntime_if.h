/* Interface between the EFI runtime driver and its clients (NVRAM). Clients
 * hold an A2XEFIRuntime* found by class-name matching and call only the
 * virtual methods, so no symbol from the runtime kext is linked. */
#ifndef A2X_EFIRUNTIME_IF_H
#define A2X_EFIRUNTIME_IF_H
#include <IOKit/IOService.h>
#include "a2x_efi.h"

class A2XEFIRuntime : public IOService
{
	OSDeclareAbstractStructors(A2XEFIRuntime)
public:
	/* All return the raw EFI_STATUS. Buffers must be kernel heap memory. */
	virtual uint64_t efiGetVariable(const uint16_t *name, const a2x_guid *g,
	    uint32_t *attr, uint64_t *size, void *data) = 0;
	virtual uint64_t efiSetVariable(const uint16_t *name, const a2x_guid *g,
	    uint32_t attr, uint64_t size, const void *data) = 0;
	virtual uint64_t efiNextName(uint64_t *namebytes, uint16_t *name, a2x_guid *g) = 0;
	virtual uint64_t efiQueryInfo(uint32_t attr, uint64_t *maxstore,
	    uint64_t *freestore, uint64_t *maxvar) = 0;
};
#endif
