/*
 * irq27_ioapic.cpp - I/O APIC interrupt controller for Intel macOS 27.
 *
 * Role: the second-level IOKit interrupt controller that owns the I/O APIC
 * redirection table.  The local APIC itself (vectors, EOI, timer, IPIs) is
 * handled inside the kernel; this driver only routes external pins.
 *
 * Consumes the nub the ACPI platform expert publishes for each MADT I/O APIC
 * entry.  Sources: Intel 82093AA datasheet, ACPI MADT,
 * Apple's open-source IOInterruptController.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOInterruptController.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/OSAtomic.h>
#include <kern/locks.h>
#include <machine/machine_routines.h>
#include <kern/thread_call.h>
#include <mach/mach_time.h>

/* Spin lock helpers that compile to lck_spin_* (KPI) rather than the
 * out-of-line IOSimpleLock* wrappers, which the 27 KPI does not export. */
static inline void SLOCK(IOSimpleLock *l)   { lck_spin_lock((lck_spin_t *)l); }
static inline void SUNLOCK(IOSimpleLock *l) { lck_spin_unlock((lck_spin_t *)l); }
static inline boolean_t SLOCK_IRQ(IOSimpleLock *l)
{
	boolean_t was = ml_set_interrupts_enabled(FALSE);
	SLOCK(l);
	return was;
}
static inline void SUNLOCK_IRQ(IOSimpleLock *l, boolean_t was)
{
	SUNLOCK(l);
	ml_set_interrupts_enabled(was);
}

extern "C" {
#include "irq27_core.h"
/* Local APIC end-of-interrupt, exported by the kernel (private KPI). */
void lapic_end_of_interrupt(void);
}

#define LOG(fmt, ...) IOLog("IOAPIC27: " fmt "\n", ##__VA_ARGS__)

class NetArm2x86IOAPIC : public IOInterruptController
{
	OSDeclareDefaultStructors(NetArm2x86IOAPIC);

	IOMemoryMap     *fMap;
	IOMemoryDescriptor *fDesc;
	volatile uint8_t *fRegs;
	IOSimpleLock    *fHwLock;
	struct irq27_io fIo;
	const OSSymbol  *fName;
	uint32_t        fBase, fLimit, fPins, fUsable, fDest, fVer;
	bool            fChildEOI;         /* we issue the local APIC EOI */
	bool            fRegisteredName;
	bool            fRegisteredParent;
	struct Pin { uint8_t level, low, known, hard; uint32_t burst; uint64_t win; } *fPin;
	/* storm guard: a conservative bound chosen here, not taken from a specification. A real level device on a PC never needs more than a few
	 * thousand interrupts per second; a stuck line re-fires every ~1-2 us. 4000 inside 10 ms (400k/s) cannot be
	 * legitimate and still trips within milliseconds of a storm starting. x86 timebase is 1:1 ns. */
	thread_call_t   fStormCall;
	volatile uint32_t fStormPin, fStormCount;
	static void stormLog(thread_call_param_t p0, thread_call_param_t)
	{
		NetArm2x86IOAPIC *s = (NetArm2x86IOAPIC *)p0;
		LOG("pin %u: level interrupt storm (over 4000 in 10 ms), pin masked; storms this boot: %u",
		    s->fStormPin, s->fStormCount);
	}
	/* Backing store for fPin and vectors.  OSData is used because the 27 KPI
	 * exports only the typed allocator (needs the vendor compiler's type
	 * signature builtin), not IOMalloc/IOMallocZero. */
	OSData          *fPinData, *fVecData;
	uint32_t fSpurious, fLastSpuriousRaw;   /* raw value of the last unmatched vector */

	static void hwWr(void *c, uint32_t off, uint32_t v)
	{
		*(volatile uint32_t *)(((NetArm2x86IOAPIC *)c)->fRegs + off) = v;
	}
	static uint32_t hwRd(void *c, uint32_t off)
	{
		return *(volatile uint32_t *)(((NetArm2x86IOAPIC *)c)->fRegs + off);
	}
	static bool propNum(IOService *p, const char *k, uint64_t *v)
	{
		OSNumber *n = OSDynamicCast(OSNumber, p->getProperty(k));
		if (!n) { return false; }
		*v = n->unsigned64BitValue();
		return true;
	}
	void freeAll();

public:
	bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
	void free() APPLE_KEXT_OVERRIDE;
	bool serializeProperties(OSSerialize *s) const APPLE_KEXT_OVERRIDE;

	IOReturn getInterruptType(IOService *nub, int source, int *type) APPLE_KEXT_OVERRIDE;
	IOInterruptAction getInterruptHandlerAddress(void) APPLE_KEXT_OVERRIDE;
	IOReturn handleInterrupt(void *refCon, IOService *nub, int source) APPLE_KEXT_OVERRIDE;

	bool vectorCanBeShared(IOInterruptVectorNumber vn, IOInterruptVector *v) APPLE_KEXT_OVERRIDE;
	void initVector(IOInterruptVectorNumber vn, IOInterruptVector *v) APPLE_KEXT_OVERRIDE;
	int  getVectorType(IOInterruptVectorNumber vn, IOInterruptVector *v) APPLE_KEXT_OVERRIDE;
	void disableVectorHard(IOInterruptVectorNumber vn, IOInterruptVector *v) APPLE_KEXT_OVERRIDE;
	void enableVector(IOInterruptVectorNumber vn, IOInterruptVector *v) APPLE_KEXT_OVERRIDE;
};

#define super IOInterruptController
OSDefineMetaClassAndStructors(NetArm2x86IOAPIC, IOInterruptController);

bool
NetArm2x86IOAPIC::start(IOService *provider)
{
	uint64_t pa = 0, v = 0;
	OSString *nm;
	int rc;

	if (!super::start(provider)) {
		return false;
	}
	fIo.wr = hwWr; fIo.rd = hwRd; fIo.ctx = this;

	/* ---- contract properties; every one is required, none guessed */
	nm = OSDynamicCast(OSString, provider->getProperty("InterruptControllerName"));
	if (!nm) { LOG("nub has no InterruptControllerName"); return false; }
	if (!propNum(provider, "Base Vector Number", &v)) { LOG("nub has no Base Vector Number"); return false; }
	fBase = (uint32_t)v;
	if (!propNum(provider, "Vector Limit", &v)) { LOG("nub has no Vector Limit"); return false; }
	fLimit = (uint32_t)v;
	fDest = propNum(provider, "Destination APIC ID", &v) ? (uint32_t)v : 0;
	fChildEOI = true;
	{
		OSBoolean *b = OSDynamicCast(OSBoolean, provider->getProperty("Parent Issues EOI"));
		if (b && b->isTrue()) { fChildEOI = false; }
	}
	rc = irq27_window_check(fBase, fLimit);
	if (rc) { LOG("vector window %u..%u: %s", fBase, fLimit, irq27_errname(rc)); return false; }

	/* ---- map the register window: IODeviceMemory[0] if given, else the
	 * "Physical Address" property (32-bit; the sign-extended form the
	 * registry shows is masked). */
	fMap = provider->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
	if (!fMap) {
		if (!propNum(provider, "Physical Address", &pa)) { LOG("no register window"); return false; }
		pa &= 0xFFFFFFFFull;
		fDesc = IOMemoryDescriptor::withAddressRange(pa, 0x1000, kIODirectionNone, kernel_task);
		if (fDesc) { fMap = fDesc->map(kIOMapInhibitCache); }
	}
	if (!fMap) { LOG("cannot map I/O APIC registers"); return false; }
	fRegs = (volatile uint8_t *)fMap->getVirtualAddress();

	rc = irq27_ioapic_probe(&fIo, &fPins, &fVer);
	if (rc) { LOG("probe: %s", irq27_errname(rc)); return false; }
	fUsable = irq27_usable_pins(fBase, fLimit, fPins);
	if (fUsable < fPins) {
		LOG("%u pins, vector window fits %u; pins %u.. stay masked and unrouted",
		    fPins, fUsable, fUsable);
	}

	fHwLock = IOSimpleLockAlloc();
	fPinData = OSData::withCapacity(sizeof(Pin) * fUsable);
	fVecData = OSData::withCapacity(sizeof(IOInterruptVector) * fUsable);
	if (!fPinData || !fVecData ||
	    !fPinData->appendBytes(NULL, sizeof(Pin) * fUsable) ||             /* NULL = zero fill */
	    !fVecData->appendBytes(NULL, sizeof(IOInterruptVector) * fUsable)) {
		return false;
	}
	fPin = (Pin *)fPinData->getBytesNoCopy();
	fStormCall = thread_call_allocate(&NetArm2x86IOAPIC::stormLog, this);   /* NULL only loses the log line */
	vectors = (IOInterruptVector *)fVecData->getBytesNoCopy();
	if (!fHwLock || !fPin || !vectors) { return false; }
	for (uint32_t i = 0; i < fUsable; i++) {
		vectors[i].interruptLock = IOLockAlloc();
		if (!vectors[i].interruptLock) { return false; }
	}
	controllerLock = IOSimpleLockAlloc();
	if (!controllerLock) { return false; }

	/* every pin masked, whatever firmware left behind */
	for (uint32_t p = 0; p < fPins; p++) {
		irq27_ioapic_program(&fIo, p, p < fUsable ? fBase + p : 0xFFu, 0, 0, 1, fDest);
	}

	setProperty("Base Vector Number", (uint64_t)fBase, 32);
	setProperty("Vector Count", (uint64_t)fUsable, 32);
	setProperty("Pin Count", (uint64_t)fPins, 32);
	setProperty("IOAPIC Version", (uint64_t)fVer, 32);

	/* name first (consumers wait on it), then the parent registration */
	fName = OSSymbol::withString(nm);
	if (!fName) { return false; }
	getPlatform()->registerInterruptController((OSSymbol *)fName, this);
	fRegisteredName = true;

	if (provider->registerInterrupt(0, this, getInterruptHandlerAddress(), NULL) != kIOReturnSuccess) {
		LOG("cannot register with the platform interrupt controller");
		return false;
	}
	fRegisteredParent = true;
	provider->enableInterrupt(0);

	registerService();
	LOG("%s: %u pins at vectors %u..%u, dest APIC %u, %s EOI",
	    nm->getCStringNoCopy(), fUsable, fBase, fBase + fUsable - 1, fDest,
	    fChildEOI ? "own" : "parent");
	return true;
}

void
NetArm2x86IOAPIC::stop(IOService *provider)
{
	if (fRegisteredParent) {
		provider->disableInterrupt(0);
		provider->unregisterInterrupt(0);
		fRegisteredParent = false;
	}
	if (fRegisteredName) {
		getPlatform()->deregisterInterruptController((OSSymbol *)fName);
		fRegisteredName = false;
	}
	if (fRegs) {
		for (uint32_t p = 0; p < fPins; p++) { irq27_ioapic_setmask(&fIo, p, 1); }
	}
	super::stop(provider);
}

/* Counters are published when the registry is read, never from the interrupt
 * path.  A nonzero "Spurious Count" with "Last Spurious Raw" = 0 means the
 * platform controller is passing source 0 instead of the raw vector. */
bool
NetArm2x86IOAPIC::serializeProperties(OSSerialize *s) const
{
	NetArm2x86IOAPIC *me = const_cast<NetArm2x86IOAPIC *>(this);
	me->setProperty("Spurious Count", (uint64_t)fSpurious, 32);
	me->setProperty("Last Spurious Raw", (uint64_t)fLastSpuriousRaw, 32);
	return super::serializeProperties(s);
}

void
NetArm2x86IOAPIC::freeAll()
{
	if (vectors) {
		for (uint32_t i = 0; i < fUsable; i++) {
			if (vectors[i].interruptLock) { IOLockFree(vectors[i].interruptLock); }
		}
		vectors = NULL;
	}
	if (fVecData) { fVecData->release(); fVecData = NULL; }
	if (fStormCall) { thread_call_cancel(fStormCall); thread_call_free(fStormCall); fStormCall = NULL; }
	if (fPinData) { fPinData->release(); fPinData = NULL; }
	fPin = NULL;
	if (controllerLock) { IOSimpleLockFree(controllerLock); controllerLock = NULL; }
	if (fHwLock) { IOSimpleLockFree(fHwLock); fHwLock = NULL; }
	if (fName) { fName->release(); fName = NULL; }
	if (fMap) { fMap->release(); fMap = NULL; }
	if (fDesc) { fDesc->release(); fDesc = NULL; }
}

void
NetArm2x86IOAPIC::free()
{
	freeAll();
	super::free();
}

/* The nub's specifier tells us trigger and polarity.  Shared controllers
 * (acting as their own nub) have no specifier property; they fall through to
 * the base class, which asks getVectorType() for the pin's recorded type. */
IOReturn
NetArm2x86IOAPIC::getInterruptType(IOService *nub, int source, int *type)
{
	OSArray *specs = OSDynamicCast(OSArray, nub->getProperty(gIOInterruptSpecifiersKey));
	OSData *d = specs ? OSDynamicCast(OSData, specs->getObject((unsigned int)source)) : NULL;

	if (d) {
		uint32_t pin; int lv, lo;
		if (irq27_spec_decode((const uint8_t *)d->getBytesNoCopy(), d->getLength(),
		    &pin, &lv, &lo) != 0 || pin >= fUsable) {
			return kIOReturnNoInterrupt;
		}
		bool clash = false;
		boolean_t s = SLOCK_IRQ(fHwLock);    /* interrupts off: the handler takes this lock (single CPU) */
		if (!fPin[pin].known) {
			fPin[pin].known = 1; fPin[pin].level = (uint8_t)lv; fPin[pin].low = (uint8_t)lo;
		} else if (fPin[pin].level != lv || fPin[pin].low != lo) {
			clash = true;
		}
		*type = fPin[pin].level ? kIOInterruptTypeLevel : kIOInterruptTypeEdge;
		SUNLOCK_IRQ(fHwLock, s);
		if (clash) { LOG("pin %u asked for with different trigger/polarity; keeping first", pin); }
		return kIOReturnSuccess;
	}
	return super::getInterruptType(nub, source, type);
}

bool
NetArm2x86IOAPIC::vectorCanBeShared(IOInterruptVectorNumber vn, IOInterruptVector *)
{
	return (uint32_t)vn < fUsable && fPin[(uint32_t)vn].level;       /* level lines share */
}

int
NetArm2x86IOAPIC::getVectorType(IOInterruptVectorNumber vn, IOInterruptVector *)
{
	return ((uint32_t)vn < fUsable && fPin[(uint32_t)vn].level) ? kIOInterruptTypeLevel : kIOInterruptTypeEdge;
}

void
NetArm2x86IOAPIC::initVector(IOInterruptVectorNumber vn, IOInterruptVector *)
{
	if ((uint32_t)vn >= fUsable) { return; }
	boolean_t s = SLOCK_IRQ(fHwLock);
	irq27_ioapic_program(&fIo, (uint32_t)vn, fBase + (uint32_t)vn, fPin[(uint32_t)vn].level, fPin[(uint32_t)vn].low, 1, fDest);
	SUNLOCK_IRQ(fHwLock, s);
}

void
NetArm2x86IOAPIC::disableVectorHard(IOInterruptVectorNumber vn, IOInterruptVector *)
{
	if ((uint32_t)vn >= fUsable) { return; }
	boolean_t s = SLOCK_IRQ(fHwLock);
	irq27_ioapic_setmask(&fIo, (uint32_t)vn, 1);
	SUNLOCK_IRQ(fHwLock, s);
}

void
NetArm2x86IOAPIC::enableVector(IOInterruptVectorNumber vn, IOInterruptVector *)
{
	if ((uint32_t)vn >= fUsable) { return; }
	boolean_t s = SLOCK_IRQ(fHwLock);
	irq27_ioapic_setmask(&fIo, (uint32_t)vn, 0);
	SUNLOCK_IRQ(fHwLock, s);
}

IOInterruptAction
NetArm2x86IOAPIC::getInterruptHandlerAddress(void)
{
	return OSMemberFunctionCast(IOInterruptAction, this, &NetArm2x86IOAPIC::handleInterrupt);
}

/*
 * Hot path.  The platform controller passes the raw vector (cpu<<8 | vector)
 * as `source`.  No locks, no allocation, no I/O APIC register access: one
 * range check, one array index, the client handler, one local APIC EOI.
 * Level pins rely on the EOI broadcast to clear Remote IRR (the kernel does
 * not set suppress-EOI-broadcast in the spurious-vector register).
 */
IOReturn
NetArm2x86IOAPIC::handleInterrupt(void *, IOService *, int source)
{
	int pin = irq27_vec_to_pin(fBase, fUsable, (uint32_t)source);

	if (__builtin_expect(pin < 0, 0)) {
		fSpurious = fSpurious + 1;
		fLastSpuriousRaw = (uint32_t)source;
		timeStampSpuriousInterrupt();
	} else {
		IOInterruptVector *v = &vectors[pin];

		v->interruptActive = 1;
		if (fPin[(uint32_t)pin].level) {
			Pin *pp = &fPin[(uint32_t)pin];
			uint64_t now = mach_absolute_time();
			if (now - pp->win > 10000000ULL) { pp->win = now; pp->burst = 0; }
			if (__builtin_expect(++pp->burst > 4000, 0)) {
				SLOCK(fHwLock);      /* interrupts are already off here */
				irq27_ioapic_setmask(&fIo, (uint32_t)pin, 1);
				SUNLOCK(fHwLock);
				v->interruptDisabledHard = 1;
				pp->burst = 0;
				fStormPin = (uint32_t)pin;
				fStormCount = fStormCount + 1;
				if (fStormCall) { thread_call_enter(fStormCall); }
				v->interruptActive = 0;
				goto eoi;
			}
		}
		if (__builtin_expect(!v->interruptDisabledSoft && v->interruptRegistered, 1)) {
			v->handler(v->target, v->refCon, v->nub, v->source);
		} else if (fPin[(uint32_t)pin].level) {
			/* nobody wants it and the line is still asserted: stop the
			 * storm; enableInterrupt() re-enables through enableVector */
			SLOCK(fHwLock);      /* interrupts are already off here */
			irq27_ioapic_setmask(&fIo, (uint32_t)pin, 1);
			SUNLOCK(fHwLock);
			v->interruptDisabledHard = 1;
		}
		v->interruptActive = 0;
	}
eoi:
	if (fChildEOI) {
		lapic_end_of_interrupt();
	}
	return kIOReturnSuccess;
}
