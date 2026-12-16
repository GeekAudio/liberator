/*
 * RTW89Bridge.cpp
 * RTW89 for macOS
 *
 * PCIe bridge for the Realtek RTL8922AE: register mapping, DMA arena and interrupt forwarding to rtw89d.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOMapper.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <kern/clock.h>

#include "rtw89bridge_abi.h"
#include "bridge_policy.h"
#include "rtwb_metadata.h"

#define RTWB_VERSION "1.0.2-park"

struct RTWBDma {
	IOBufferMemoryDescriptor *bmd;
	IODMACommand *dc;
	uint64_t iova, size;
	uint64_t gen;	/* parked buffers: the client generation that released it (see bridge_policy.h) */
};

class RTW89Bridge : public IOService {
	OSDeclareDefaultStructors(RTW89Bridge)
public:
	IOService *probe(IOService *provider, SInt32 *score) override;
	bool start(IOService *provider) override;
	void stop(IOService *provider) override;
	void free() override;

	IOReturn clientAttach(IOUserClient *c);
	void clientDetach(IOUserClient *c);
	IOReturn info(uint64_t *out);
	IOReturn info2(uint64_t *out);
	IOReturn publishMac(IOUserClient *client, const uint64_t *in);
	IOReturn cfgRead(uint64_t off, uint64_t width, uint64_t *val);
	IOReturn cfgWrite(uint64_t off, uint64_t width, uint64_t val);
	IOReturn busLead(uint64_t on);
	IOReturn dmaAlloc(uint64_t size, uint64_t *handle, uint64_t *iova, uint64_t *outSize);
	IOReturn dmaFree(uint64_t handle);
	IOReturn irqArm(uint64_t on);
	IOReturn irqWait(uint64_t last, uint64_t ms, uint64_t *count);
	IOReturn memoryFor(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory);

private:
	void teardownLocked();
	void freeOneLocked(uint32_t i);
	void releaseDma(RTWBDma *d);
	bool parkLocked(RTWBDma *d);
	void releaseParkedLocked(bool all);
	bool reuseParkedLocked(uint64_t size, RTWBDma *out);
	void wakeWaiters();
	static void irqAction(OSObject *owner, IOInterruptEventSource *src, int count);

	IOPCIDevice *fPci;
	IODeviceMemory *fBar2;
	IODeviceMemory *fBar0;
	IOMapper *fMapper;
	IOWorkLoop *fWL;
	IOInterruptEventSource *fIrq;
	IOLock *fLock;
	IOLock *fIrqLock;
	IOUserClient *fClient;
	bool fHavePermanentMac;
	uint8_t fPermanentMac[6];
	uint64_t fIrqCount, fWaitGen;
	int fMsiIndex;
	bool fOpened, fBusLead, fIrqArmed, fStopping;
	uint32_t fDmaBufs;
	uint64_t fDmaBytes;
	RTWBDma *fPark;
	uint32_t fParkBufs;
	uint64_t fParkBytes, fGen;
	uint64_t fParked, fReused, fReleased;
	struct rtwb_range fProt[RTWB_MAX_PROTECT];
	unsigned fNProt;
	RTWBDma *fDma;
};

OSDefineMetaClassAndStructors(RTW89Bridge, IOService)

IOService *RTW89Bridge::probe(IOService *provider, SInt32 *score)
{
	IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);

	if (!pci || pci->configRead32(kIOPCIConfigVendorID) != RTWB_PCI_ID)
		return nullptr;
	return IOService::probe(provider, score);
}

bool RTW89Bridge::start(IOService *provider)
{
	const struct rtwb_range fixed[] = RTWB_FIXED_PROTECT;
	uint8_t cap = 0;
	int type = 0;

	fMsiIndex = -1;
	fHavePermanentMac = false;
	bzero(fPermanentMac, sizeof(fPermanentMac));
	if (!IOService::start(provider))
		return false;
	fPci = OSDynamicCast(IOPCIDevice, provider);
	fLock = IOLockAlloc();
	fIrqLock = IOLockAlloc();
	fDma = (RTWBDma *)IOMallocZero(sizeof(RTWBDma) * RTWB_DMA_MAX_BUFS);
	fPark = (RTWBDma *)IOMallocZero(sizeof(RTWBDma) * RTWB_DMA_MAX_BUFS);
	if (!fPci || !fLock || !fIrqLock || !fDma || !fPark) {
		IOLog("RTW89Bridge: start refused — no PCI provider or allocation failed\n");
		goto fail;
	}
	if (!fPci->open(this)) {
		IOLog("RTW89Bridge: start refused — the IOPCIDevice is open by someone else\n");
		goto fail;
	}
	fOpened = true;

	fPci->setBusMasterEnable(false);
	fPci->setMemoryEnable(true);

	/* A personality opts in to BAR 0 (rtwb-bar0) and may say BAR 2 is optional (rtwb-bar2-optional). The Realtek personality
	 * says neither: BAR 2 is required, at least 4 KiB, and BAR 0 is never exposed, exactly as before ABI 3. */
	{
		OSBoolean *wantBar0 = OSDynamicCast(OSBoolean, getProperty("rtwb-bar0"));
		OSBoolean *bar2Optional = OSDynamicCast(OSBoolean, getProperty("rtwb-bar2-optional"));
		bool bar0On = wantBar0 && wantBar0->isTrue();
		bool bar2Opt = bar2Optional && bar2Optional->isTrue();

		fBar2 = fPci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress2);
		if (!bar2Opt && (!fBar2 || fBar2->getLength() < 0x1000)) {
			IOLog("RTW89Bridge: start refused — BAR2 %s\n", fBar2 ? "shorter than 4 KiB" : "absent");
			fBar2 = nullptr;
			goto fail;
		}
		if (fBar2 && fBar2->getLength() < 0x1000)
			fBar2 = nullptr;
		if (bar0On) {
			fBar0 = fPci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
			if (fBar0 && fBar0->getLength() < 0x1000)
				fBar0 = nullptr;
		}
		if (bar2Opt && !fBar2 && !fBar0) {
			IOLog("RTW89Bridge: start refused — neither BAR2 nor BAR0 is usable\n");
			goto fail;
		}
		if (fBar2)
			fBar2->retain();
		if (fBar0)
			fBar0->retain();
	}

	fMapper = IOMapper::copyMapperForDevice(fPci);

	for (unsigned i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++)
		fProt[fNProt++] = fixed[i];
	if (fPci->findPCICapability(kIOPCICapabilityIDMSI, &cap) && cap)
		fProt[fNProt++] = (struct rtwb_range){ cap, 24 };
	cap = 0;
	if (fPci->findPCICapability(kIOPCICapabilityIDMSIX, &cap) && cap)
		fProt[fNProt++] = (struct rtwb_range){ cap, 12 };
	cap = 0;
	if (fPci->findPCICapability(kIOPCICapabilityIDPowerManagement, &cap) && cap)
		fProt[fNProt++] = (struct rtwb_range){ (uint32_t)cap + 4, 2 };

	for (int i = 0; fPci->getInterruptType(i, &type) == kIOReturnSuccess; i++) {
		if (type & kIOInterruptTypePCIMessaged) {
			fMsiIndex = i;
			break;
		}
	}
	if (rtwb_irq_allowed(fMsiIndex >= 0)) {
		fWL = IOWorkLoop::workLoop();
		fIrq = fWL ? IOInterruptEventSource::interruptEventSource(this, irqAction, fPci, fMsiIndex) : nullptr;
		if (!fIrq || fWL->addEventSource(fIrq) != kIOReturnSuccess) {
			IOLog("RTW89Bridge: MSI index %d found but its event source failed — interrupts refused\n", fMsiIndex);
			if (fIrq) {
				fIrq->release();
				fIrq = nullptr;
			}
		}

	}

	setProperty("rtwb-version", RTWB_VERSION);
	setProperty("rtwb-abi", RTWB_ABI_VERSION, 32);
	setProperty(RTWB_META_ABI_PROPERTY, RTWB_META_ABI, 32);
	setProperty("rtwb-bar2-length", fBar2 ? fBar2->getLength() : 0, 64);
	setProperty("rtwb-bar0-length", fBar0 ? fBar0->getLength() : 0, 64);
	setProperty("rtwb-mapper", fMapper != nullptr);
	setProperty("rtwb-msi-index", (uint64_t)(int64_t)fMsiIndex, 64);
	setProperty("IOUserClientClass", "RTW89BridgeClient");
	registerService();
	IOLog("RTW89Bridge %s: attached, BAR2 %llu B, DMA %s, MSI index %d, bus lead OFF\n", RTWB_VERSION,
	      (unsigned long long)(fBar2 ? fBar2->getLength() : 0), fMapper ? "MAPPED (IOMMU)" : "PHYS (no IOMMU: contiguous, below 4 GiB)",
	      fMsiIndex);
	return true;

fail:
	stop(provider);
	return false;
}

void RTW89Bridge::stop(IOService *provider)
{
	if (fLock) {
		IOLockLock(fLock);
		fStopping = true;
		teardownLocked();
		IOLockUnlock(fLock);
	}
	wakeWaiters();
	if (fIrq) {
		fIrq->disable();
		if (fWL)
			fWL->removeEventSource(fIrq);
		fIrq->release();
		fIrq = nullptr;
	}
	if (fOpened) {
		fPci->setBusMasterEnable(false);
		fPci->close(this);
		fOpened = false;
	}
	if (fLock && fPark) {
		/* bus mastering is off for good and the next owner probes from a reset chip */
		IOSleep(10);
		IOLockLock(fLock);
		releaseParkedLocked(true);
		IOLockUnlock(fLock);
	}
	IOService::stop(provider);
}

void RTW89Bridge::free()
{
	if (fWL)
		fWL->release();
	if (fMapper)
		fMapper->release();
	if (fBar2)
		fBar2->release();
	if (fBar0)
		fBar0->release();
	if (fDma)
		IOFree(fDma, sizeof(RTWBDma) * RTWB_DMA_MAX_BUFS);
	if (fPark)
		IOFree(fPark, sizeof(RTWBDma) * RTWB_DMA_MAX_BUFS);
	if (fLock)
		IOLockFree(fLock);
	if (fIrqLock)
		IOLockFree(fIrqLock);
	IOService::free();
}

void RTW89Bridge::wakeWaiters()
{
	if (!fIrqLock)
		return;
	IOLockLock(fIrqLock);
	fWaitGen++;
	IOLockWakeup(fIrqLock, &fIrqCount, false);
	IOLockUnlock(fIrqLock);
}

void RTW89Bridge::irqAction(OSObject *owner, IOInterruptEventSource *src, int count)
{
	RTW89Bridge *me = (RTW89Bridge *)owner;

	IOLockLock(me->fIrqLock);
	me->fIrqCount += (uint64_t)count;
	IOLockWakeup(me->fIrqLock, &me->fIrqCount, false);
	IOLockUnlock(me->fIrqLock);
}

void RTW89Bridge::releaseDma(RTWBDma *d)
{
	d->dc->clearMemoryDescriptor();
	d->dc->release();
	d->bmd->release();
	*d = (RTWBDma){ nullptr, nullptr, 0, 0, 0 };
}

/* A buffer the client gives up is parked, not freed: the chip may still hold its address (bridge_policy.h). */
bool RTW89Bridge::parkLocked(RTWBDma *d)
{
	for (int pass = 0; pass < 2; pass++) {
		for (uint32_t j = 0; j < RTWB_DMA_MAX_BUFS; j++) {
			if (fPark[j].bmd)
				continue;
			fPark[j] = *d;
			fPark[j].gen = fGen;
			fParkBufs++;
			fParkBytes += d->size;
			fParked++;
			return true;
		}
		releaseParkedLocked(false);	/* full: make room from buffers that are already safe to release */
	}
	return false;
}

void RTW89Bridge::releaseParkedLocked(bool all)
{
	for (uint32_t j = 0; j < RTWB_DMA_MAX_BUFS; j++) {
		RTWBDma *p = &fPark[j];

		if (!p->bmd || (!all && !rtwb_park_release_ok(p->gen, fGen)))
			continue;
		fParkBufs--;
		fParkBytes -= p->size;
		fReleased++;
		releaseDma(p);
	}
}

bool RTW89Bridge::reuseParkedLocked(uint64_t size, RTWBDma *out)
{
	for (uint32_t j = 0; j < RTWB_DMA_MAX_BUFS; j++) {
		RTWBDma *p = &fPark[j];

		if (!p->bmd || !rtwb_park_reuse_ok(p->size, size))
			continue;
		*out = *p;
		out->gen = 0;
		*p = (RTWBDma){ nullptr, nullptr, 0, 0, 0 };
		fParkBufs--;
		fParkBytes -= out->size;
		fReused++;
		return true;
	}
	return false;
}

void RTW89Bridge::freeOneLocked(uint32_t i)
{
	RTWBDma *d = &fDma[i];

	if (!d->bmd)
		return;
	fDmaBufs--;
	fDmaBytes -= d->size;
	if (!parkLocked(d)) {
		/* every parked buffer is younger than RTWB_PARK_GENERATIONS: said loudly, never silently */
		IOLog("RTW89Bridge: park full (%u buffers, %llu KiB) - releasing a buffer the chip may still address\n",
		      fParkBufs, (unsigned long long)(fParkBytes >> 10));
		releaseDma(d);
		return;
	}
	*d = (RTWBDma){ nullptr, nullptr, 0, 0, 0 };
}

void RTW89Bridge::teardownLocked()
{
	if (fOpened)
		fPci->setBusMasterEnable(false);
	fBusLead = false;
	if (fIrqArmed && fIrq)
		fIrq->disable();
	fIrqArmed = false;
	if (fDmaBufs)
		IOSleep(2);
	for (uint32_t i = 0; fDma && i < RTWB_DMA_MAX_BUFS; i++)
		freeOneLocked(i);
	if (fPark) {
		fGen++;
		releaseParkedLocked(false);
		IOLog("RTW89Bridge: client %llu gone - parked %u buffers (%llu KiB); totals parked %llu reused %llu released %llu\n",
		      (unsigned long long)fGen, fParkBufs, (unsigned long long)(fParkBytes >> 10), (unsigned long long)fParked,
		      (unsigned long long)fReused, (unsigned long long)fReleased);
	}
}

IOReturn RTW89Bridge::clientAttach(IOUserClient *c)
{
	IOReturn r = kIOReturnSuccess;

	IOLockLock(fLock);
	if (fStopping)
		r = kIOReturnOffline;
	else if (fClient)
		r = kIOReturnExclusiveAccess;
	else
		fClient = c;
	IOLockUnlock(fLock);
	return r;
}

void RTW89Bridge::clientDetach(IOUserClient *c)
{
	IOLockLock(fLock);
	if (fClient == c) {
		teardownLocked();
		fClient = nullptr;
	}
	IOLockUnlock(fLock);
	wakeWaiters();
}

IOReturn RTW89Bridge::publishMac(IOUserClient *client, const uint64_t *in)
{
    uint8_t mac[6];
    bool firstPublish = false;
    if (!rtwb_metadata_decode_mac(in, 6, mac))
        return kIOReturnBadArgument;
    IOReturn result = kIOReturnSuccess;
    IOLockLock(fLock);
    if (fStopping || fClient != client) {
        result = kIOReturnNotAttached;
    } else if (fHavePermanentMac &&
               !rtwb_metadata_mac_equal(fPermanentMac, mac)) {
        result = kIOReturnNotPermitted;
    } else if (!setProperty(RTWB_MAC_PROPERTY, mac, sizeof(mac))) {
        result = kIOReturnNoMemory;
    } else {
        firstPublish = !fHavePermanentMac;
        memcpy(fPermanentMac, mac, sizeof(mac));
        fHavePermanentMac = true;
    }
    IOLockUnlock(fLock);

    if (result == kIOReturnSuccess && firstPublish) {
        OSBoolean *again = OSDynamicCast(OSBoolean, getProperty("rtwb-rematch-on-mac"));
        if (again != nullptr && again->isTrue()) {
            IOLog("RTW89Bridge: permanent address published; re-registering for matching\n");
            setProperty("rtwb-rematched-on-mac", true);
            registerService();
        }
    }
    return result;
}

IOReturn RTW89Bridge::info(uint64_t *out)
{
	IOLockLock(fLock);
	out[RTWB_INFO_ABI] = RTWB_ABI_VERSION;
	out[RTWB_INFO_CONFIG_ID] = fPci->configRead32(kIOPCIConfigVendorID);
	out[RTWB_INFO_BAR2_LEN] = fBar2 ? fBar2->getLength() : 0;
	out[RTWB_INFO_MAPPER] = rtwb_dma_mode(fMapper != nullptr);
	out[RTWB_INFO_BUS_LEAD] = fBusLead;
	out[RTWB_INFO_IRQ_ARMED] = fIrqArmed;
	out[RTWB_INFO_MSI_INDEX] = fIrq ? (uint64_t)fMsiIndex : UINT64_MAX;
	out[RTWB_INFO_DMA_BUFS] = fDmaBufs;
	out[RTWB_INFO_DMA_BYTES] = fDmaBytes;
	IOLockUnlock(fLock);
	IOLockLock(fIrqLock);
	out[RTWB_INFO_IRQ_COUNT] = fIrqCount;
	IOLockUnlock(fIrqLock);
	return kIOReturnSuccess;
}

IOReturn RTW89Bridge::info2(uint64_t *out)
{
	out[RTWB_INFO2_ABI] = RTWB_ABI_VERSION_BAR0;
	out[RTWB_INFO2_BAR0_LEN] = fBar0 ? fBar0->getLength() : 0;
	out[RTWB_INFO2_FLAGS] = fBar2 ? 0 : RTWB_INFO2_F_BAR2_ABSENT;
	return kIOReturnSuccess;
}

IOReturn RTW89Bridge::cfgRead(uint64_t off, uint64_t width, uint64_t *val)
{
	if (!rtwb_cfg_ok(off, width, 0, fProt, fNProt))
		return kIOReturnBadArgument;
	switch (width) {
	case 1: *val = fPci->extendedConfigRead8(off); break;
	case 2: *val = fPci->extendedConfigRead16(off); break;
	default: *val = fPci->extendedConfigRead32(off); break;
	}
	return kIOReturnSuccess;
}

IOReturn RTW89Bridge::cfgWrite(uint64_t off, uint64_t width, uint64_t val)
{
	if (!rtwb_cfg_ok(off, width, 1, fProt, fNProt) || (width < 8 && val >> (width * 8)))
		return kIOReturnBadArgument;
	switch (width) {
	case 1: fPci->extendedConfigWrite8(off, (UInt8)val); break;
	case 2: fPci->extendedConfigWrite16(off, (UInt16)val); break;
	default: fPci->extendedConfigWrite32(off, (UInt32)val); break;
	}
	return kIOReturnSuccess;
}

IOReturn RTW89Bridge::busLead(uint64_t on)
{
	if (on > 1)
		return kIOReturnBadArgument;
	IOLockLock(fLock);
	fPci->setBusMasterEnable(on != 0);
	fBusLead = on != 0;
	IOLockUnlock(fLock);
	return kIOReturnSuccess;
}

IOReturn RTW89Bridge::dmaAlloc(uint64_t size, uint64_t *handle, uint64_t *iova, uint64_t *outSize)
{
	IODMACommand::Segment64 seg[2];
	IOBufferMemoryDescriptor *bmd = nullptr;
	IODMACommand *dc = nullptr;
	const unsigned mode = rtwb_dma_mode(fMapper != nullptr);
	UInt64 off = 0;
	UInt32 nseg = 2;
	IOReturn r;
	uint32_t slot;

	IOLockLock(fLock);
	for (slot = 0; slot < RTWB_DMA_MAX_BUFS && fDma[slot].bmd; slot++)
		;
	if (slot == RTWB_DMA_MAX_BUFS) {
		r = kIOReturnNoSpace;
		goto out;
	}
	if (reuseParkedLocked(size, &fDma[slot])) {
		bzero(fDma[slot].bmd->getBytesNoCopy(), fDma[slot].size);
		fDmaBufs++;
		fDmaBytes += fDma[slot].size;
		*handle = slot + 1;
		*iova = fDma[slot].iova;
		*outSize = fDma[slot].size;
		r = kIOReturnSuccess;
		goto out;
	}
	if (!rtwb_dma_ok(size, fDmaBufs, fDmaBytes + fParkBytes))
		releaseParkedLocked(false);
	if (!rtwb_dma_ok(size, fDmaBufs, fDmaBytes + fParkBytes)) {
		r = kIOReturnNoSpace;
		goto out;
	}
	size = rtwb_dma_round(size);

	bmd = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryKernelUserShared | (mode == RTWB_DMA_PHYS ? kIOMemoryPhysicallyContiguous : 0),
	    size, mode == RTWB_DMA_PHYS ? rtwb_phys_mask(RTWB_DMA_ADDR_BITS) : 0xFFFFFFFFFFFFF000ULL);
	if (!bmd) {
		r = kIOReturnNoMemory;
		goto out;
	}
	bzero(bmd->getBytesNoCopy(), size);
	dc = IODMACommand::withSpecification(kIODMACommandOutputHost64, RTWB_DMA_ADDR_BITS, 0,
	    mode == RTWB_DMA_PHYS ? IODMACommand::kBypassed : IODMACommand::kMapped, 0, 1, fMapper, nullptr);
	if (!dc) {
		r = kIOReturnNoMemory;
		goto out;
	}
	r = dc->setMemoryDescriptor(bmd, true);
	if (r != kIOReturnSuccess)
		goto out;
	r = dc->genIOVMSegments(&off, seg, &nseg);
	if (r != kIOReturnSuccess)
		goto out;
	if (!rtwb_seg_ok(nseg, seg[0].fLength, seg[0].fIOVMAddr, size, RTWB_DMA_ADDR_BITS)) {
		IOLog("RTW89Bridge: DMA %llu B refused — %u segment(s), first %#llx+%#llx\n", (unsigned long long)size,
		      (unsigned)nseg, (unsigned long long)seg[0].fIOVMAddr, (unsigned long long)seg[0].fLength);
		r = kIOReturnNotAligned;
		goto out;
	}
	if (mode == RTWB_DMA_PHYS) {
		IOByteCount plen = 0;
		addr64_t phys = bmd->getPhysicalSegment(0, &plen, kIOMemoryMapperNone);

		if (!rtwb_phys_seg_ok(seg[0].fIOVMAddr, phys, plen, size)) {
			IOLog("RTW89Bridge: PHYS DMA %llu B refused — iova %#llx, own pages %#llx+%#llx (bounced or split)\n",
			      (unsigned long long)size, (unsigned long long)seg[0].fIOVMAddr, (unsigned long long)phys,
			      (unsigned long long)plen);
			r = kIOReturnNotAligned;
			goto out;
		}
	}
	fDma[slot] = (RTWBDma){ bmd, dc, seg[0].fIOVMAddr, size, 0 };
	bmd = nullptr;
	dc = nullptr;
	fDmaBufs++;
	fDmaBytes += size;
	*handle = slot + 1;
	*iova = fDma[slot].iova;
	*outSize = size;
out:
	if (dc) {
		dc->clearMemoryDescriptor();
		dc->release();
	}
	if (bmd)
		bmd->release();
	IOLockUnlock(fLock);
	return r;
}

IOReturn RTW89Bridge::dmaFree(uint64_t handle)
{
	IOReturn r = kIOReturnSuccess;

	IOLockLock(fLock);
	if (!rtwb_free_ok(fBusLead))
		r = kIOReturnBusy;
	else if (handle == 0 || handle > RTWB_DMA_MAX_BUFS || !fDma[handle - 1].bmd)
		r = kIOReturnBadArgument;
	else
		freeOneLocked((uint32_t)(handle - 1));
	IOLockUnlock(fLock);
	return r;
}

IOReturn RTW89Bridge::irqArm(uint64_t on)
{
	IOReturn r = kIOReturnSuccess;

	if (on > 1)
		return kIOReturnBadArgument;
	IOLockLock(fLock);
	if (!rtwb_irq_allowed(fIrq != nullptr)) {
		r = kIOReturnUnsupported;
	} else if (on && !fIrqArmed) {
		fIrq->enable();
		fIrqArmed = true;
	} else if (!on && fIrqArmed) {
		fIrq->disable();
		fIrqArmed = false;
	}
	IOLockUnlock(fLock);
	return r;
}

IOReturn RTW89Bridge::irqWait(uint64_t last, uint64_t ms, uint64_t *count)
{
	uint64_t deadline, gen;

	if (!rtwb_wait_ok(ms))
		return kIOReturnBadArgument;
	clock_interval_to_deadline((uint32_t)ms, kMillisecondScale, &deadline);
	IOLockLock(fIrqLock);
	gen = fWaitGen;
	while (fIrqCount == last && fWaitGen == gen && !fStopping) {
		if (IOLockSleepDeadline(fIrqLock, &fIrqCount, deadline, THREAD_INTERRUPTIBLE) != THREAD_AWAKENED)
			break;
	}
	*count = fIrqCount;
	IOLockUnlock(fIrqLock);
	return kIOReturnSuccess;
}

IOReturn RTW89Bridge::memoryFor(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
	IOReturn r = kIOReturnBadArgument;

	IOLockLock(fLock);
	if (type == RTWB_MEM_BAR2 && fBar2) {
		fBar2->retain();
		*memory = fBar2;
		*options = kIOMapInhibitCache;
		r = kIOReturnSuccess;
	} else if (type == RTWB_MEM_BAR0 && fBar0) {
		fBar0->retain();
		*memory = fBar0;
		*options = kIOMapInhibitCache;
		r = kIOReturnSuccess;
	} else if (type > RTWB_MEM_DMA_BASE && type <= RTWB_MEM_DMA_BASE + RTWB_DMA_MAX_BUFS &&
	           fDma[type - RTWB_MEM_DMA_BASE - 1].bmd) {
		IOBufferMemoryDescriptor *bmd = fDma[type - RTWB_MEM_DMA_BASE - 1].bmd;
		bmd->retain();
		*memory = bmd;
		*options = 0;
		r = kIOReturnSuccess;
	}
	IOLockUnlock(fLock);
	return r;
}

class RTW89BridgeClient : public IOUserClient {
	OSDeclareDefaultStructors(RTW89BridgeClient)
public:
	bool initWithTask(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties) override;
	bool start(IOService *provider) override;
	IOReturn clientClose() override;
	IOReturn clientDied() override;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch,
	                        OSObject *target, void *reference) override;
	IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;

private:
	RTW89Bridge *fBridge;
	bool fAttached;
};

OSDefineMetaClassAndStructors(RTW89BridgeClient, IOUserClient)

bool RTW89BridgeClient::initWithTask(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties)
{

	if (clientHasPrivilege(owningTask, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
		return false;
	return IOUserClient::initWithTask(owningTask, securityID, type, properties);
}

bool RTW89BridgeClient::start(IOService *provider)
{
	fBridge = OSDynamicCast(RTW89Bridge, provider);
	if (!fBridge || !IOUserClient::start(provider))
		return false;
	if (fBridge->clientAttach(this) != kIOReturnSuccess)
		return false;
	fAttached = true;
	return true;
}

IOReturn RTW89BridgeClient::clientClose()
{
	if (fAttached) {
		fBridge->clientDetach(this);
		fAttached = false;
	}
	terminate();
	return kIOReturnSuccess;
}

IOReturn RTW89BridgeClient::clientDied()
{
	return clientClose();
}

IOReturn RTW89BridgeClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
	if (!fAttached)
		return kIOReturnNotAttached;
	return fBridge->memoryFor(type, options, memory);
}

IOReturn RTW89BridgeClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a,
                                           IOExternalMethodDispatch *dispatch, OSObject *target, void *reference)
{
	static const uint8_t nin[RTWB_SEL_COUNT] = { 0, 2, 3, 1, 1, 1, 1, 2, 0 };
	static const uint8_t nout[RTWB_SEL_COUNT] = { RTWB_INFO_N, 1, 0, 0, 3, 0, 0, 1, RTWB_INFO2_N };
	const uint64_t *in;
	uint64_t *out;

	if (!fAttached)
		return kIOReturnNotAttached;
    if (!a)
        return kIOReturnBadArgument;

    if (selector == RTWB_META_INFO || selector == RTWB_META_PUBLISH_MAC) {
        const uint32_t ni = selector == RTWB_META_INFO ? 0 : 6;
        const uint32_t no = selector == RTWB_META_INFO ? 2 : 0;
        if (a->scalarInputCount != ni || a->scalarOutputCount != no ||
            (ni && !a->scalarInput) || (no && !a->scalarOutput) ||
            a->structureInputSize || a->structureOutputSize ||
            a->structureInputDescriptor || a->structureOutputDescriptor ||
            a->asyncWakePort)
            return kIOReturnBadArgument;
        if (selector == RTWB_META_INFO) {
            a->scalarOutput[0] = RTWB_META_ABI;
            a->scalarOutput[1] = RTWB_META_FEAT_MAC;
            return kIOReturnSuccess;
        }
        return fBridge->publishMac(this, a->scalarInput);
    }

	if (selector >= RTWB_SEL_COUNT || a->scalarInputCount != nin[selector] ||
	    a->scalarOutputCount != nout[selector] || a->structureInputSize || a->structureOutputSize ||
	    a->structureInputDescriptor || a->structureOutputDescriptor || a->asyncWakePort)
		return kIOReturnBadArgument;
	in = a->scalarInput;
	out = a->scalarOutput;
	switch (selector) {
	case RTWB_SEL_INFO:      return fBridge->info(out);
	case RTWB_SEL_INFO2:     return fBridge->info2(out);
	case RTWB_SEL_CFG_READ:  return fBridge->cfgRead(in[0], in[1], &out[0]);
	case RTWB_SEL_CFG_WRITE: return fBridge->cfgWrite(in[0], in[1], in[2]);
	case RTWB_SEL_BUS_LEAD:  return fBridge->busLead(in[0]);
	case RTWB_SEL_DMA_ALLOC: return fBridge->dmaAlloc(in[0], &out[0], &out[1], &out[2]);
	case RTWB_SEL_DMA_FREE:  return fBridge->dmaFree(in[0]);
	case RTWB_SEL_IRQ_ARM:   return fBridge->irqArm(in[0]);
	case RTWB_SEL_IRQ_WAIT:  return fBridge->irqWait(in[0], in[1], &out[0]);
	}
	return kIOReturnBadArgument;
}
