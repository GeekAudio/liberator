/*
 * RTW89Legacy.cpp
 * RTW89 for macOS
 *
 * The RTL8922AE as a client of Apple's IO80211FamilyLegacy.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/network/IOOutputQueue.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/network/IONetworkMedium.h>
#include <sys/kpi_mbuf.h>
#include <kern/clock.h>
#include <stddef.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>

#include "IO80211Controller.h"
#include "IO80211Interface.h"
#include "IO80211VirtualInterface.h"
#include "apple80211_ioc.h"

#define RTWL_LOG(fmt, ...) IOLog("RTW89Legacy: " fmt "\n", ## __VA_ARGS__)

#define RTWL_SIOCGA80211 0xC03069C9u
#define RTWL_SIOCSA80211 0x803069C8u

class RTW89LegacyInterface : public IO80211Interface {
	OSDeclareDefaultStructors(RTW89LegacyInterface);
public:

	virtual bool init(IONetworkController *c) APPLE_KEXT_OVERRIDE;
};
OSDefineMetaClassAndStructors(RTW89LegacyInterface, IO80211Interface);

bool RTW89LegacyInterface::init(IONetworkController *c)
{
	if (!IO80211Interface::init(c))
		return false;
	RTWL_LOG("interface init ok");
	return true;
}

class RTW89LegacyP2PInterface : public IO80211P2PInterface {
	OSDeclareDefaultStructors(RTW89LegacyP2PInterface);
public:

	virtual bool init(IO80211Controller *ctrl, ether_addr *addr,
	                  unsigned int role, char const *name) APPLE_KEXT_OVERRIDE;
};
OSDefineMetaClassAndStructors(RTW89LegacyP2PInterface, IO80211P2PInterface);

bool RTW89LegacyP2PInterface::init(IO80211Controller *ctrl, ether_addr *addr,
                                   unsigned int role, char const *name)
{
	if (!IO80211P2PInterface::init(ctrl, addr, role, name))
		return false;
	RTWL_LOG("virtual interface init ok: role=%u name=%s", role, name ? name : "(null)");
	return true;
}

#define RTWL_CMD_NONE 0
#define RTWL_CMD_SCAN 1
#define RTWL_CMD_ASSOC 2
#define RTWL_CMD_DISASSOC 3
struct rtwl_assoc { UInt32 seq; UInt32 raw_len; UInt8 raw[0x210]; UInt32 key_len; UInt8 key_raw[0x80]; };
struct rtwl_link  { UInt32 up; UInt8 bssid[6]; UInt16 channel; UInt16 chflags; SInt16 rssi; UInt32 rate_mbps;
                    UInt8 ssid_len; UInt8 ssid[32]; UInt8 pad[3]; UInt8 mac[6]; UInt8 pad2[2]; };
static_assert(sizeof(struct rtwl_assoc) == 0x29c, "rtwl_assoc ABI");
static_assert(sizeof(struct rtwl_link) == 64, "rtwl_link ABI");
#define RTWL_TXQ 64
#define RTWL_FRAME 1600
struct rtwl_cmd { UInt32 cmd; UInt32 seq; UInt8 ssid_len; UInt8 ssid[32]; UInt8 pad[3]; };
struct rtwl_bss_rec {
	UInt8 bssid[6]; UInt8 ssid_len; UInt8 nrates; UInt8 ssid[32];
	UInt16 channel; UInt16 chflags; SInt16 rssi; SInt16 noise; UInt16 beacon_int; UInt16 cap;
	UInt8 rates[15]; UInt8 pad; UInt16 ie_len; UInt8 ie[1024];
};
static_assert(sizeof(struct rtwl_cmd) == 44, "rtwl_cmd ABI");
static_assert(sizeof(struct rtwl_bss_rec) == 1094, "rtwl_bss_rec ABI");
#define RTWL_SCAN_REC 0x490
struct rtwl_scan_node { struct rtwl_scan_node *next; struct rtwl_scan_node *all; UInt8 rec[RTWL_SCAN_REC]; };

class RTW89Legacy;
class RTW89LegacyClient : public IOUserClient {
	OSDeclareDefaultStructors(RTW89LegacyClient);
public:
	virtual bool     initWithTask(task_t t, void *sid, UInt32 type, OSDictionary *p) APPLE_KEXT_OVERRIDE;
	virtual bool     start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
	virtual IOReturn externalMethod(uint32_t sel, IOExternalMethodArguments *a, IOExternalMethodDispatch *d,
	                                OSObject *target, void *ref) APPLE_KEXT_OVERRIDE;
	RTW89Legacy *fOwner;
	task_t       fTask;
};

class IO80211WorkLoop : public IOWorkLoop {
public:
	static IO80211WorkLoop *workLoop();
};

class RTW89Legacy : public IO80211Controller {
	OSDeclareDefaultStructors(RTW89Legacy);
	friend class RTW89LegacyClient;

public:
	virtual bool       init(OSDictionary *d) APPLE_KEXT_OVERRIDE;
	virtual IOService *probe(IOService *p, SInt32 *score) APPLE_KEXT_OVERRIDE;
	virtual bool       start(IOService *p) APPLE_KEXT_OVERRIDE;
	virtual void       stop(IOService *p) APPLE_KEXT_OVERRIDE;
	virtual void       free(void) APPLE_KEXT_OVERRIDE;
	virtual IOWorkLoop *getWorkLoop(void) const APPLE_KEXT_OVERRIDE;
	virtual IOReturn newUserClient(task_t t, void *sid, UInt32 type, OSDictionary *p, IOUserClient **h) APPLE_KEXT_OVERRIDE;
	virtual void *useAppleRSNSupplicant(IO80211Interface *i) APPLE_KEXT_OVERRIDE;
	virtual void *useAppleRSNSupplicant(IO80211VirtualInterface *v) APPLE_KEXT_OVERRIDE;

	IOReturn uc(uint32_t sel, IOExternalMethodArguments *a);
	static IOReturn ucGated(OSObject *o, void *sel, void *a, void *, void *);
	IOReturn scanResult(void *data);
	void     linkUp(void);
	void     linkDown(const char *why);
	IOReturn scanResultInner(void *data);
	void     scanFree(void);
	void     scanDone(const char *why);

	virtual UInt32              outputPacket(mbuf_t m, void *param) APPLE_KEXT_OVERRIDE;
	virtual UInt32              getFeatures(void) const APPLE_KEXT_OVERRIDE;
	virtual const OSString     *newVendorString(void) const APPLE_KEXT_OVERRIDE;
	virtual const OSString     *newModelString(void) const APPLE_KEXT_OVERRIDE;
	virtual IOReturn            getPacketFilters(const OSSymbol *g, UInt32 *f) const APPLE_KEXT_OVERRIDE;
	virtual IOReturn            enable(IONetworkInterface *i) APPLE_KEXT_OVERRIDE;
	virtual IOReturn            disable(IONetworkInterface *i) APPLE_KEXT_OVERRIDE;
	virtual IONetworkInterface *createInterface(void) APPLE_KEXT_OVERRIDE;
	virtual bool                configureInterface(IONetworkInterface *i) APPLE_KEXT_OVERRIDE;
	virtual IOReturn            getHardwareAddress(IOEthernetAddress *a) APPLE_KEXT_OVERRIDE;
	virtual IOReturn            setPromiscuousMode(bool on) APPLE_KEXT_OVERRIDE;
	virtual IOReturn            setMulticastMode(bool on) APPLE_KEXT_OVERRIDE;
	virtual IOReturn            setMulticastList(IOEthernetAddress *a, UInt32 n) APPLE_KEXT_OVERRIDE;

	virtual IOReturn requestPacketTx(void *a0, unsigned int a1) APPLE_KEXT_OVERRIDE;
	virtual IOReturn apple80211Request(unsigned int req, int type,
	                                   IO80211Interface *itf, void *data) APPLE_KEXT_OVERRIDE;
	virtual IOReturn apple80211VirtualRequest(unsigned int req, int type,
	                                   IO80211VirtualInterface *vif, void *data) APPLE_KEXT_OVERRIDE;
	virtual IOReturn stopDMA(void) APPLE_KEXT_OVERRIDE;
	virtual UInt32   hardwareOutputQueueDepth(IO80211Interface *itf) APPLE_KEXT_OVERRIDE;

	virtual void *   apple80211_ioctl(IO80211Interface *itf, __ifnet *ifp,
	                                  unsigned long cmd, void *data) APPLE_KEXT_OVERRIDE;
	virtual IOReturn monitorModeSetEnabled(IO80211Interface *itf, bool on,
	                                       unsigned int flags) APPLE_KEXT_OVERRIDE;
	virtual IOReturn performCountryCodeOperation(IO80211Interface *itf,
	                                       IO80211CountryCodeOp op) APPLE_KEXT_OVERRIDE;
	virtual IOReturn enableFeature(IO80211FeatureCode code, void *data) APPLE_KEXT_OVERRIDE;
	virtual void *   requiresExplicitMBufRelease(void) APPLE_KEXT_OVERRIDE;
	virtual void *   flowIdSupported(void) APPLE_KEXT_OVERRIDE;
	virtual void *   getLogPipes(CCPipe **a, CCPipe **b, CCPipe **c) APPLE_KEXT_OVERRIDE;
	virtual void *   enablePacketTimestamping(void) APPLE_KEXT_OVERRIDE;
	virtual void *   disablePacketTimestamping(void) APPLE_KEXT_OVERRIDE;
	virtual void *   isAssociatedToMovingNetwork(void) APPLE_KEXT_OVERRIDE;

	virtual IO80211VirtualInterface *createVirtualInterface(ether_addr *addr,
	                                   unsigned int role) APPLE_KEXT_OVERRIDE;
	virtual IOReturn enableVirtualInterface(IO80211VirtualInterface *v) APPLE_KEXT_OVERRIDE;
	virtual IOReturn disableVirtualInterface(IO80211VirtualInterface *v) APPLE_KEXT_OVERRIDE;
	virtual IOReturn setVirtualHardwareAddress(IO80211VirtualInterface *v,
	                                   ether_addr *a) APPLE_KEXT_OVERRIDE;

private:
	IOService  *fBridge;
	IOWorkLoop *fWorkLoop;
	IOWorkLoop *fOwnWL;
	IONetworkInterface *fNetIf;
	IOCommandGate *fGate;
	int         fScanState;
	struct rtwl_scan_node *fScanHead, *fScanAll;
	UInt64      fScanStartNs;
	UInt32      fScanCount;
	struct rtwl_cmd fCmd;
	UInt32      fCmdSeq;
	UInt32      fSrCalls, fSrNull, fSrOk; IOReturn fSrLast;

	struct rtwl_assoc fAssoc;
	struct rtwl_link  fLink;
	IONetworkMedium  *fMedium;
	UInt8      *fTxBuf; UInt16 fTxLen[RTWL_TXQ]; UInt32 fTxHead, fTxN, fTxDrop, fTxOut, fRxIn;
	OSArray    *fIoctlLog;
	bool        fPublish;
	bool        fCreateVif;
	UInt32      fIoctlCount;

	bool  flag(const char *key);
	void  noteIoctl(const char *dir, int type);
};
OSDefineMetaClassAndStructors(RTW89Legacy, IO80211Controller);

bool RTW89Legacy::flag(const char *key)
{
	OSBoolean *b = OSDynamicCast(OSBoolean, getProperty(key));
	return b && b->isTrue();
}

void RTW89Legacy::noteIoctl(const char *dir, int type)
{
	fIoctlCount++;
	if (!fIoctlLog || fIoctlLog->getCount() >= 512)
		return;
	char buf[32];
	snprintf(buf, sizeof(buf), "%s:%d", dir, type);
	OSString *s = OSString::withCString(buf);
	if (s) { fIoctlLog->setObject(s); s->release(); }

	if (OSArray *snap = OSArray::withArray(fIoctlLog)) { setProperty("rtwl-ioctl-log", snap); snap->release(); }
	setProperty("rtwl-ioctl-count", fIoctlCount, 32);
}

bool RTW89Legacy::init(OSDictionary *d)
{
	if (!IO80211Controller::init(d))
		return false;
	fBridge = NULL; fWorkLoop = NULL; fOwnWL = NULL; fNetIf = NULL; fGate = NULL; fScanState = 0; fScanHead = NULL; fScanAll = NULL; fScanStartNs = 0; fScanCount = 0; bzero(&fCmd, sizeof(fCmd)); fCmdSeq = 0; fSrCalls = fSrNull = fSrOk = 0; fSrLast = 0; bzero(&fAssoc, sizeof(fAssoc)); bzero(&fLink, sizeof(fLink)); fMedium = NULL; fTxBuf = NULL; fTxHead = fTxN = fTxDrop = fTxOut = fRxIn = 0; bzero(fTxLen, sizeof(fTxLen)); fIoctlLog = NULL; fPublish = false; fCreateVif = false; fIoctlCount = 0;
	return true;
}

void RTW89Legacy::free(void)
{
	if (fIoctlLog) { fIoctlLog->release(); fIoctlLog = NULL; }
	scanFree();
	if (fTxBuf) { IOFree(fTxBuf, RTWL_TXQ * RTWL_FRAME); fTxBuf = NULL; }
	if (fMedium) { fMedium->release(); fMedium = NULL; }
	bzero(&fAssoc, sizeof(fAssoc));
	if (fGate) { if (fOwnWL) fOwnWL->removeEventSource(fGate); fGate->release(); fGate = NULL; }
	if (fOwnWL) { fOwnWL->release(); fOwnWL = NULL; }
	IO80211Controller::free();
}

void RTW89Legacy::scanFree(void)
{
	struct rtwl_scan_node *n = fScanAll;
	while (n) { struct rtwl_scan_node *x = n->all; IOFree(n, sizeof(*n)); n = x; }
	fScanAll = NULL; fScanHead = NULL; fScanCount = 0;
}

void RTW89Legacy::scanDone(const char *why)
{
	fScanState = 1; fScanHead = fScanAll ? fScanHead : NULL;
	if (fCmd.cmd == RTWL_CMD_SCAN) bzero(&fCmd, sizeof(fCmd));
	setProperty("rtwl-scan", why);
	setProperty("rtwl-scan-count", fScanCount, 32);
	if (fNetIf) ((IO80211Interface *)fNetIf)->postMessage(0xA , NULL, 0);
}

IOReturn RTW89Legacy::scanResult(void *data)
{

	fSrCalls++; if (!data) fSrNull++;
	IOReturn rc = scanResultInner(data);
	fSrLast = rc; if (rc == 0) fSrOk++;
	setProperty("rtwl-sr-calls", fSrCalls, 32); setProperty("rtwl-sr-null", fSrNull, 32);
	setProperty("rtwl-sr-ok", fSrOk, 32); setProperty("rtwl-sr-last", (UInt64)fSrLast, 32);
	return rc;
}

IOReturn RTW89Legacy::scanResultInner(void *data)
{
	if (fScanState < 0) {
		UInt64 now; clock_get_uptime(&now); absolutetime_to_nanoseconds(now, &now);
		if (now - fScanStartNs > 20000000000ULL) scanDone("timeout-no-daemon");
	}
	if (fScanState == 0) return 0x10;
	if (fScanState < 0)  return 0xc;
	if (!data)           return 0x16;
	if (!fScanHead)      return 0x5;
	*(void **)data = fScanHead->rec;
	fScanHead = fScanHead->next;
	return 0;
}

IOReturn RTW89Legacy::newUserClient(task_t t, void *sid, UInt32 type, OSDictionary *p, IOUserClient **h)
{
	RTW89LegacyClient *c = new RTW89LegacyClient;
	if (!c || !c->initWithTask(t, sid, type, p)) { if (c) c->release(); return kIOReturnNotPrivileged; }
	if (!c->attach(this) || !c->start(this)) { c->detach(this); c->release(); return kIOReturnError; }
	*h = c;
	return kIOReturnSuccess;
}

IOReturn RTW89Legacy::ucGated(OSObject *o, void *sel, void *a, void *, void *)
{
	return ((RTW89Legacy *)o)->uc((uint32_t)(uintptr_t)sel, (IOExternalMethodArguments *)a);
}

IOReturn RTW89Legacy::uc(uint32_t sel, IOExternalMethodArguments *a)
{
	switch (sel) {
	case 0: {
		if (!a->structureOutput || a->structureOutputSize < sizeof(fCmd)) return kIOReturnBadArgument;
		memcpy(a->structureOutput, &fCmd, sizeof(fCmd)); a->structureOutputSize = sizeof(fCmd);
		if (fCmd.cmd == RTWL_CMD_SCAN) setProperty("rtwl-scan", "taken-by-daemon");
		return kIOReturnSuccess; }
	case 1: {
		const struct rtwl_bss_rec *b = (const struct rtwl_bss_rec *)a->structureInput;
		if (!b || a->structureInputSize < offsetof(struct rtwl_bss_rec, ie)) return kIOReturnBadArgument;
		if (fScanState >= 0 || fScanCount >= 256) return kIOReturnNotReady;
		struct rtwl_scan_node *n = (struct rtwl_scan_node *)IOMallocZero(sizeof(*n));
		if (!n) return kIOReturnNoMemory;
		UInt8 *r = n->rec; UInt32 v;
		v = 1;               memcpy(r + 0x00, &v, 4);
		v = 1;               memcpy(r + 0x04, &v, 4);
		v = b->channel;      memcpy(r + 0x08, &v, 4);
		v = b->chflags;      memcpy(r + 0x0c, &v, 4);
		memcpy(r + 0x12, &b->noise, 2); memcpy(r + 0x16, &b->rssi, 2);
		memcpy(r + 0x18, &b->beacon_int, 2); memcpy(r + 0x1a, &b->cap, 2);
		memcpy(r + 0x1c, b->bssid, 6);
		UInt8 nr = b->nrates > 15 ? 15 : b->nrates; r[0x22] = nr;
		for (int i = 0; i < nr; i++) { v = b->rates[i]; memcpy(r + 0x24 + 4 * i, &v, 4); }
		UInt8 sl = b->ssid_len > 32 ? 32 : b->ssid_len; r[0x60] = sl; memcpy(r + 0x61, b->ssid, sl);
		UInt16 il = b->ie_len > 0x400 ? 0x400 : b->ie_len;
		size_t have = a->structureInputSize - offsetof(struct rtwl_bss_rec, ie);
		if (il > have) il = (UInt16)have;
		memcpy(r + 0x8a, &il, 2); memcpy(r + 0x8c, b->ie, il);

		struct rtwl_scan_node **tail = &fScanAll; while (*tail) tail = &(*tail)->all; *tail = n;
		if (!fScanHead) fScanHead = n; else { struct rtwl_scan_node *x = fScanHead; while (x->next) x = x->next; x->next = n; }
		fScanCount++;
		return kIOReturnSuccess; }
	case 3: {
		if (!a->structureOutput || a->structureOutputSize < sizeof(fAssoc)) return kIOReturnBadArgument;
		memcpy(a->structureOutput, &fAssoc, sizeof(fAssoc)); a->structureOutputSize = sizeof(fAssoc);
		if (fCmd.cmd == RTWL_CMD_ASSOC || fCmd.cmd == RTWL_CMD_DISASSOC) bzero(&fCmd, sizeof(fCmd));
		setProperty("rtwl-assoc", "taken-by-daemon"); return kIOReturnSuccess; }
	case 4: {
		const struct rtwl_link *l = (const struct rtwl_link *)a->structureInput;
		if (!l || a->structureInputSize < sizeof(*l)) return kIOReturnBadArgument;
		if (l->up) { fLink = *l; linkUp(); } else linkDown("daemon-down");
		return kIOReturnSuccess; }
	case 5: {
		if (!a->structureOutput || a->structureOutputSize < RTWL_FRAME) return kIOReturnBadArgument;
		if (!fTxN || !fTxBuf) { a->structureOutputSize = 0; return kIOReturnSuccess; }
		UInt16 n = fTxLen[fTxHead]; memcpy(a->structureOutput, fTxBuf + fTxHead * RTWL_FRAME, n);
		a->structureOutputSize = n; fTxHead = (fTxHead + 1) % RTWL_TXQ; fTxN--; fTxOut++;
		return kIOReturnSuccess; }
	case 6: {
		const UInt8 *f = (const UInt8 *)a->structureInput; UInt32 n = a->structureInputSize;
		if (!f || n < 14 || n > RTWL_FRAME || !fNetIf || !fLink.up) return kIOReturnNotReady;
		mbuf_t m = allocatePacket(n); if (!m) return kIOReturnNoMemory;
		mbuf_copyback(m, 0, n, f, MBUF_DONTWAIT);
		((IO80211Interface *)fNetIf)->inputPacket(m, n, 0, NULL); fRxIn++;
		return kIOReturnSuccess; }
	case 2:
		if (fScanState < 0) scanDone("done-by-daemon");
		return kIOReturnSuccess;
	}
	return kIOReturnUnsupported;
}

OSDefineMetaClassAndStructors(RTW89LegacyClient, IOUserClient);

bool RTW89LegacyClient::initWithTask(task_t t, void *sid, UInt32 type, OSDictionary *p)
{

	if (IOUserClient::clientHasPrivilege(t, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) return false;
	if (!IOUserClient::initWithTask(t, sid, type, p)) return false;
	fTask = t; fOwner = NULL;
	return true;
}

bool RTW89LegacyClient::start(IOService *provider)
{
	fOwner = OSDynamicCast(RTW89Legacy, provider);
	return fOwner && IOUserClient::start(provider);
}

IOReturn RTW89LegacyClient::clientClose(void)
{
	if (!isInactive()) terminate();
	return kIOReturnSuccess;
}

IOReturn RTW89LegacyClient::externalMethod(uint32_t sel, IOExternalMethodArguments *a, IOExternalMethodDispatch *d,
                                           OSObject *target, void *ref)
{
	if (!fOwner || !fOwner->fGate) return kIOReturnNotReady;
	return fOwner->fGate->runAction(RTW89Legacy::ucGated, (void *)(uintptr_t)sel, a);
}

void *RTW89Legacy::useAppleRSNSupplicant(IO80211Interface *i)        { return NULL; }
void *RTW89Legacy::useAppleRSNSupplicant(IO80211VirtualInterface *v) { return NULL; }

IOWorkLoop *RTW89Legacy::getWorkLoop(void) const
{
	return fOwnWL;
}

IOService *RTW89Legacy::probe(IOService *p, SInt32 *score)
{
	IOService *r = IO80211Controller::probe(p, score);
	setProperty("rtwl-probed", true);
	return r ? r : this;
}

bool RTW89Legacy::start(IOService *p)
{
	fBridge    = p;
	fIoctlLog  = OSArray::withCapacity(64);
	fPublish   = flag("rtwl-publish-interface");
	fCreateVif = flag("rtwl-create-vif");

	if (!fOwnWL)
		fOwnWL = IO80211WorkLoop::workLoop();
	if (fOwnWL && !fGate) {
		fGate = IOCommandGate::commandGate(this);
		if (fGate && fOwnWL->addEventSource(fGate) != kIOReturnSuccess) { fGate->release(); fGate = NULL; }
		setProperty("rtwl-gate", fGate != NULL);
	}
	fWorkLoop = getWorkLoop();
	setProperty("rtwl-workloop", fWorkLoop ? true : false);
	if (!fWorkLoop) {
		RTWL_LOG("refusing to start: no work loop");
		setProperty("rtwl-start-state", "no-workloop");
		return false;
	}
	if (!fWorkLoop->getThread()) {
		RTWL_LOG("refusing to start: work loop has no thread");
		setProperty("rtwl-start-state", "workloop-without-thread");
		return false;
	}

	if (!flag("rtwl-call-super-start")) {
		setProperty("rtwl-start-state", "matched-no-super");
		RTWL_LOG("matched; super::start not called (gated off)");
		return true;
	}

	if (!IO80211Controller::start(p)) {
		setProperty("rtwl-start-state", "super-start-refused");
		RTWL_LOG("IO80211Controller::start refused");
		return false;
	}

	setProperty("rtwl-start-state", fPublish ? "started-publishing" : "started-not-published");

	{
		OSDictionary *md = OSDictionary::withCapacity(1);
		IONetworkMedium *m = IONetworkMedium::medium(0x80 , 11000000);
		bool pub = false;
		if (md && m) { IONetworkMedium::addMedium(md, m); pub = publishMediumDictionary(md); setSelectedMedium(m); setCurrentMedium(m);
		               setLinkStatus(kIONetworkLinkValid, m); }
		setProperty("rtwl-medium", pub ? "80211-published" : "medium-FAILED");
		if (m) { fMedium = m; }
		if (md) md->release();
		if (!fTxBuf) fTxBuf = (UInt8 *)IOMallocZero(RTWL_TXQ * RTWL_FRAME);
	}
	if (fPublish) {

		if (!attachInterface(&fNetIf, true) || !fNetIf) {
			setProperty("rtwl-attach", "attachInterface-failed");
			RTWL_LOG("attachInterface failed");
		} else {
			fNetIf->registerService();
			setProperty("rtwl-attach", fNetIf->getName() ? fNetIf->getName() : "attached");
			RTWL_LOG("interface attached: %s", fNetIf->getName() ? fNetIf->getName() : "?");
		}
	}
	RTWL_LOG("started (publish=%d createVif=%d)", fPublish, fCreateVif);
	registerService();
	return true;
}

void RTW89Legacy::stop(IOService *p)
{
	setProperty("rtwl-start-state", "stopped");
	IO80211Controller::stop(p);
}

struct rtwl_capability_data { UInt32 version; UInt8 capabilities[10]; } __attribute__((packed));
struct rtwl_phymode_data    { UInt32 version; UInt32 phy_mode; UInt32 active_phy_mode; };
struct rtwl_version_data    { UInt32 version; UInt16 string_len; char string[256]; } __attribute__((packed));
struct rtwl_locale_data     { UInt32 version; UInt32 locale; };
struct rtwl_cc_data         { UInt32 version; UInt8 cc[3]; } __attribute__((packed));
struct rtwl_state_data      { UInt32 version; UInt32 state; };
struct rtwl_power_data      { UInt32 version; UInt32 num_radios; UInt32 power_state[3]; };
struct rtwl_txpower_data    { UInt32 version; UInt32 txpower_unit; SInt32 txpower; };

static void rtwl_vstr(struct rtwl_version_data *v, const char *s)
{
	v->version = 1;
	size_t n = strlen(s); if (n > sizeof(v->string) - 1) n = sizeof(v->string) - 1;
	memcpy(v->string, s, n); v->string[n] = 0; v->string_len = (UInt16)n;
}

static IOReturn rtwl_get_identity(int type, void *data)
{
	if (!data) return kIOReturnBadArgument;
	switch (type) {
	case 12: {
		static const UInt8 caps[10] = { 0xeb, 0x7e, 0xef, 0x29, 0xad, 0x08, 0x8d, 0x84, 0xc8, 0x08 };
		struct rtwl_capability_data *d = (struct rtwl_capability_data *)data;
		d->version = 1; memcpy(d->capabilities, caps, sizeof(caps)); return kIOReturnSuccess; }
	case 14: { struct rtwl_phymode_data *d = (struct rtwl_phymode_data *)data;
		d->version = 1; d->phy_mode = 0x9f; d->active_phy_mode = 0x80; return kIOReturnSuccess; }
	case 43: rtwl_vstr((struct rtwl_version_data *)data,
		"Realtek RTL8922AE 1.0 (rtw89 RTW89Legacy-0.4)"); return kIOReturnSuccess;
	case 44: rtwl_vstr((struct rtwl_version_data *)data,
		"vendorid: 0x10ec\ndeviceid: 0x8922\nchipnum: 0x8922\nchiprev: 0x2\nbus: 0x1\n"); return kIOReturnSuccess;
	case 28: { struct rtwl_locale_data *d = (struct rtwl_locale_data *)data;
		d->version = 1; d->locale = 1; return kIOReturnSuccess; }
	case 51: { struct rtwl_cc_data *d = (struct rtwl_cc_data *)data;
		d->version = 1; d->cc[0] = 'U'; d->cc[1] = 'S'; d->cc[2] = 0; return kIOReturnSuccess; }
	case 13: { struct rtwl_state_data *d = (struct rtwl_state_data *)data;
		d->version = 1; d->state = 0; return kIOReturnSuccess; }
	case 19: { struct rtwl_power_data *d = (struct rtwl_power_data *)data;
		d->version = 1; d->num_radios = 3; d->power_state[0] = d->power_state[1] = d->power_state[2] = 1; return kIOReturnSuccess; }
	case 27: {
		static const UInt32 tab[][2] = { {1, 0x8a}, {2, 0x8a}, {3, 0x8a}, {4, 0x8a}, {5, 0x8a}, {6, 0x8a}, {7, 0x8a}, {8, 0x8a}, {9, 0x8a}, {10, 0x8a}, {11, 0x8a}, {36, 0x92}, {40, 0x92}, {44, 0x92}, {48, 0x92}, {52, 0x112}, {56, 0x112}, {60, 0x112}, {64, 0x112}, {100, 0x112}, {104, 0x112}, {108, 0x112}, {112, 0x112}, {116, 0x112}, {120, 0x112}, {124, 0x112}, {128, 0x112}, {132, 0x112}, {136, 0x112}, {140, 0x112}, {144, 0x112}, {149, 0x92}, {153, 0x92}, {157, 0x92}, {161, 0x92}, {165, 0x92}, {40, 0x94}, {48, 0x94}, {56, 0x114}, {64, 0x114}, {104, 0x114}, {112, 0x114}, {120, 0x114}, {128, 0x114}, {136, 0x114}, {144, 0x114}, {153, 0x94}, {161, 0x94}, {36, 0x294}, {44, 0x294}, {52, 0x314}, {60, 0x314}, {100, 0x314}, {108, 0x314}, {116, 0x314}, {124, 0x314}, {132, 0x314}, {140, 0x314}, {149, 0x294}, {157, 0x294}, {36, 0x490}, {52, 0x510}, {100, 0x510}, {116, 0x510}, {132, 0x510}, {149, 0x490}, {40, 0x490}, {56, 0x510}, {104, 0x510}, {120, 0x510}, {136, 0x510}, {153, 0x490}, {44, 0x490}, {60, 0x510}, {108, 0x510}, {124, 0x510}, {140, 0x510}, {157, 0x490}, {48, 0x490}, {64, 0x510}, {112, 0x510}, {128, 0x510}, {144, 0x510}, {161, 0x490} };
		UInt32 *d = (UInt32 *)data; UInt32 n = sizeof(tab) / sizeof(tab[0]);
		d[0] = 1; d[1] = n;
		for (UInt32 i = 0; i < n; i++) { d[2 + 3 * i] = 1; d[3 + 3 * i] = tab[i][0]; d[4 + 3 * i] = tab[i][1]; }
		return kIOReturnSuccess; }
	case 15: { UInt32 *d = (UInt32 *)data; d[0] = 1; d[1] = 1; return kIOReturnSuccess; }
	case 17: { static const UInt32 v[4] = { 1, 1, 0, (UInt32)-77 }; memcpy(data, v, sizeof(v)); return kIOReturnSuccess; }
	case 195: { static const UInt8 v[18] = { 1,0,0,0, 9,0,0,0, 2,0,0,0, 0x50,0,0,0, 0x20,3 }; memcpy(data, v, sizeof(v)); return kIOReturnSuccess; }
	case 8:  { UInt32 *d = (UInt32 *)data; d[0] = 1; d[1] = 0; return kIOReturnSuccess; }
	case 7:  { struct rtwl_txpower_data *d = (struct rtwl_txpower_data *)data;
		d->version = 1; d->txpower_unit = 1; d->txpower = 1496; return kIOReturnSuccess; }
	}
	return kIOReturnUnsupported;
}

IOReturn RTW89Legacy::apple80211Request(unsigned int req, int type,
                                        IO80211Interface *itf, void *data)
{

	if (fWorkLoop && !fWorkLoop->inGate()) {
		setProperty("rtwl-ioctl-off-gate", true);
		return kIOReturnNotPermitted;
	}
	if (req != RTWL_SIOCGA80211 && req != RTWL_SIOCSA80211) {
		setProperty("rtwl-ioctl-bad-req", true);
		return kIOReturnBadArgument;
	}
	noteIoctl(req == RTWL_SIOCGA80211 ? "get" : "set", type);
	if (req == RTWL_SIOCGA80211 && type == 11)
		return scanResult(data);
	if (req == RTWL_SIOCSA80211 && type == 10) {
		scanFree(); fScanState = -1; clock_get_uptime(&fScanStartNs); absolutetime_to_nanoseconds(fScanStartNs, &fScanStartNs);
		bzero(&fCmd, sizeof(fCmd)); fCmd.cmd = RTWL_CMD_SCAN; fCmd.seq = ++fCmdSeq;
		setProperty("rtwl-scan", "requested");
		return kIOReturnSuccess;
	}
	if (req == RTWL_SIOCSA80211 && type == 20 && data) {
		memcpy(fAssoc.raw, data, sizeof(fAssoc.raw)); fAssoc.raw_len = sizeof(fAssoc.raw); fAssoc.seq = ++fCmdSeq;
		bzero(&fCmd, sizeof(fCmd)); fCmd.cmd = RTWL_CMD_ASSOC; fCmd.seq = fAssoc.seq;
		UInt32 sl; memcpy(&sl, (UInt8 *)data + 0xC, 4); if (sl > 32) sl = 32; fCmd.ssid_len = (UInt8)sl; memcpy(fCmd.ssid, (UInt8 *)data + 0x10, sl);
		setProperty("rtwl-assoc", "requested"); setProperty("rtwl-assoc-ssid-len", sl, 32);
		return kIOReturnSuccess;
	}
	if (req == RTWL_SIOCSA80211 && type == 3 && data) {
		memcpy(fAssoc.key_raw, data, sizeof(fAssoc.key_raw)); memcpy(&fAssoc.key_len, (UInt8 *)data + 4, 4);
		UInt32 ct; memcpy(&ct, (UInt8 *)data + 8, 4);
		setProperty("rtwl-key-len", fAssoc.key_len, 32); setProperty("rtwl-key-cipher", ct, 32);
		return kIOReturnSuccess;
	}
	if (req == RTWL_SIOCSA80211 && type == 22) {
		bzero(&fCmd, sizeof(fCmd)); fCmd.cmd = RTWL_CMD_DISASSOC; fCmd.seq = ++fCmdSeq; linkDown("disassoc-requested");
		return kIOReturnSuccess;
	}

	if (req == RTWL_SIOCGA80211 && data && (type == 50 || type == 2 || type == 29)) {
		UInt32 *d = (UInt32 *)data; d[0] = 1;
		if (type == 50) d[1] = fLink.up ? 0 : (fAssoc.seq ? 0xFFFF : 0xFFFF);
		else if (type == 2) { UInt16 lo, up; memcpy(&lo, fAssoc.raw + 6, 2); memcpy(&up, fAssoc.raw + 8, 2); d[1] = lo; d[2] = up; }
		else { d[1] = 0; d[2] = 0; }
		return kIOReturnSuccess;
	}
	if (req == RTWL_SIOCGA80211 && fLink.up) {
		UInt32 *d = (UInt32 *)data; if (!d) return kIOReturnBadArgument;
		switch (type) {
		case 1:  d[0] = 1; d[1] = fLink.ssid_len; memcpy(&d[2], fLink.ssid, fLink.ssid_len); return kIOReturnSuccess;
		case 9:  d[0] = 1; memcpy(&d[1], fLink.bssid, 6); return kIOReturnSuccess;
		case 4:  d[0] = 1; d[1] = 1; d[2] = fLink.channel; d[3] = fLink.chflags; return kIOReturnSuccess;
		case 16: d[0] = 1; d[1] = 1; d[2] = 0; d[3] = (UInt32)(SInt32)fLink.rssi; d[4] = (UInt32)(SInt32)fLink.rssi; return kIOReturnSuccess;
		case 13: d[0] = 1; d[1] = 4; return kIOReturnSuccess;
		case 8:  d[0] = 1; d[1] = 1; d[2] = fLink.rate_mbps; return kIOReturnSuccess;
		}
	}
	if (req == RTWL_SIOCGA80211)
		return rtwl_get_identity(type, data);
	if (type == 19) return kIOReturnSuccess;
	return kIOReturnUnsupported;
}

IOReturn RTW89Legacy::apple80211VirtualRequest(unsigned int req, int type,
                                               IO80211VirtualInterface *vif, void *data)
{
	noteIoctl("vif", type);
	return kIOReturnUnsupported;
}

IO80211VirtualInterface *RTW89Legacy::createVirtualInterface(ether_addr *addr, unsigned int role)
{

	IO80211VirtualInterface *out = NULL;
	setProperty("rtwl-vif-role-asked", role, 32);
	if (role - 3u > 3u)
		return NULL;
	if (!fCreateVif) {
		setProperty("rtwl-vif", "gated-off");
		return NULL;
	}
	const char *name = (role == 6) ? "awdl" : "p2p";
	char unit[16];
	snprintf(unit, sizeof(unit), "%s", name);

	RTW89LegacyP2PInterface *v = new RTW89LegacyP2PInterface;
	if (!v)
		return NULL;
	if (!v->init(this, addr, role, unit)) {
		v->release();
		setProperty("rtwl-vif", "init-failed");
		return NULL;
	}
	setProperty("rtwl-vif", name);
	out = v;
	return out;
}

IOReturn RTW89Legacy::enableVirtualInterface(IO80211VirtualInterface *v)  { return kIOReturnSuccess; }
IOReturn RTW89Legacy::disableVirtualInterface(IO80211VirtualInterface *v) { return kIOReturnSuccess; }
IOReturn RTW89Legacy::setVirtualHardwareAddress(IO80211VirtualInterface *v, ether_addr *a)
{ return kIOReturnSuccess; }

IONetworkInterface *RTW89Legacy::createInterface(void)
{
	if (!fPublish) {
		setProperty("rtwl-interface", "gated-off");
		return NULL;
	}
	RTW89LegacyInterface *i = new RTW89LegacyInterface;
	if (i && !i->init(this)) { i->release(); return NULL; }
	setProperty("rtwl-interface", i ? "created" : "alloc-failed");
	return i;
}

bool     RTW89Legacy::configureInterface(IONetworkInterface *i) { return IO80211Controller::configureInterface(i); }
UInt32   RTW89Legacy::outputPacket(mbuf_t m, void *param)
{

	if (!m) return kIOReturnOutputDropped;
	size_t n = mbuf_pkthdr_len(m);
	if (!fLink.up || !fTxBuf || n < 14 || n > RTWL_FRAME || fTxN >= RTWL_TXQ) { fTxDrop++; freePacket(m); return kIOReturnOutputDropped; }
	UInt32 slot = (fTxHead + fTxN) % RTWL_TXQ;
	mbuf_copydata(m, 0, n, fTxBuf + slot * RTWL_FRAME); fTxLen[slot] = (UInt16)n; fTxN++;
	freePacket(m);
	return kIOReturnOutputSuccess;
}

void RTW89Legacy::linkUp(void)
{

	static const UInt8 zero[6] = { 0 };
	if (fNetIf && memcmp(fLink.mac, zero, 6) != 0) {
		errno_t e = ifnet_set_lladdr(fNetIf->getIfnet(), fLink.mac, 6);
		setProperty("rtwl-lladdr", e == 0 ? "chip-mac" : "set-failed");
	}
	if (fMedium) setLinkStatus(kIONetworkLinkValid | kIONetworkLinkActive, fMedium, (UInt64)(fLink.rate_mbps ? fLink.rate_mbps : 144) * 1000000ULL);
	if (fNetIf) { ((IO80211Interface *)fNetIf)->setLinkState((IO80211LinkState)2 , 0);
	              ((IO80211Interface *)fNetIf)->postMessage(9 , NULL, 0); }
	setProperty("rtwl-link", "up");
}

void RTW89Legacy::linkDown(const char *why)
{
	bool was = fLink.up; bzero(&fLink, sizeof(fLink)); fTxN = 0;
	if (fMedium) setLinkStatus(kIONetworkLinkValid, fMedium);
	if (was && fNetIf) ((IO80211Interface *)fNetIf)->setLinkState((IO80211LinkState)1 , 0);
	setProperty("rtwl-link", why);
}
IOReturn RTW89Legacy::requestPacketTx(void *a0, unsigned int a1)        { return kIOReturnUnsupported; }
IOReturn RTW89Legacy::stopDMA(void)                                     { return kIOReturnSuccess; }
UInt32   RTW89Legacy::hardwareOutputQueueDepth(IO80211Interface *itf)   { return 0; }
UInt32   RTW89Legacy::getFeatures(void) const                           { return 0; }
IOReturn RTW89Legacy::enable(IONetworkInterface *i)                     { return kIOReturnSuccess; }
IOReturn RTW89Legacy::disable(IONetworkInterface *i)                    { return kIOReturnSuccess; }
IOReturn RTW89Legacy::setPromiscuousMode(bool on)                       { return kIOReturnSuccess; }
IOReturn RTW89Legacy::setMulticastMode(bool on)                         { return kIOReturnSuccess; }
IOReturn RTW89Legacy::setMulticastList(IOEthernetAddress *a, UInt32 n)  { return kIOReturnSuccess; }
IOReturn RTW89Legacy::getPacketFilters(const OSSymbol *g, UInt32 *f) const
{ return IO80211Controller::getPacketFilters(g, f); }

const OSString *RTW89Legacy::newVendorString(void) const { return OSString::withCString("Realtek"); }
const OSString *RTW89Legacy::newModelString(void)  const { return OSString::withCString("RTL8922AE"); }

#define RTWB_MAC_PROPERTY "rtwb-mac"

IOReturn RTW89Legacy::getHardwareAddress(IOEthernetAddress *a)
{
	if (!a)
		return kIOReturnBadArgument;

	if (fBridge) {
		OSData *d = OSDynamicCast(OSData, fBridge->getProperty(RTWB_MAC_PROPERTY));
		if (d && d->getLength() == sizeof(a->bytes)) {
			memcpy(a->bytes, d->getBytesNoCopy(), sizeof(a->bytes));
			setProperty("rtwl-mac-is-placeholder", false);
			setProperty("rtwl-mac-source", "bridge");
			return kIOReturnSuccess;
		}
		setProperty("rtwl-mac-source", d ? "bridge-property-wrong-length" : "bridge-property-absent");
	} else {
		setProperty("rtwl-mac-source", "no-provider");
	}

	static const UInt8 placeholder[6] = { 0x02, 0x00, 0x00, 0x89, 0x22, 0x01 };
	memcpy(a->bytes, placeholder, sizeof(a->bytes));
	setProperty("rtwl-mac-is-placeholder", true);
	return kIOReturnSuccess;
}

void *RTW89Legacy::apple80211_ioctl(IO80211Interface *itf, __ifnet *ifp, unsigned long cmd, void *data)
{ noteIoctl("ifnet", (int)cmd); return NULL; }

IOReturn RTW89Legacy::monitorModeSetEnabled(IO80211Interface *itf, bool on, unsigned int flags)
{ setProperty("rtwl-monitor-asked", on); return kIOReturnUnsupported; }

IOReturn RTW89Legacy::performCountryCodeOperation(IO80211Interface *itf, IO80211CountryCodeOp op)
{ return kIOReturnUnsupported; }

IOReturn RTW89Legacy::enableFeature(IO80211FeatureCode code, void *data)
{ return kIOReturnUnsupported; }

void *RTW89Legacy::requiresExplicitMBufRelease(void) { return NULL; }
void *RTW89Legacy::flowIdSupported(void)             { return NULL; }
void *RTW89Legacy::enablePacketTimestamping(void)    { return NULL; }
void *RTW89Legacy::disablePacketTimestamping(void)   { return NULL; }
void *RTW89Legacy::isAssociatedToMovingNetwork(void) { return NULL; }

void *RTW89Legacy::getLogPipes(CCPipe **a, CCPipe **b, CCPipe **c)
{
	if (a) *a = NULL;
	if (b) *b = NULL;
	if (c) *c = NULL;
	return NULL;
}
