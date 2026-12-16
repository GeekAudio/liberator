/*
 * RTW89Wifi.cpp
 * RTW89 for macOS
 *
 * The RTL8922AE as a client of the Wi-Fi family that macOS 27 ships. The radio shows in the system's own Wi-Fi
 * menu and Settings, and the system's own agents scan, join and roam through it.
 *
 * Two objects face the family: a controller (this file) and one station interface (RTW89WifiInterface.cpp). The
 * radio itself is driven by the daemon, as with RTW89Legacy and RTW89Ether: the daemon scans, authenticates,
 * associates and runs the key exchange, and it speaks to this driver through the same seven selectors. What this
 * driver adds is the translation between those selectors and the family's requests and events.
 *
 * The family classes are declared in io80211_family.h from their slot names; the functions called in the families
 * are bound by exported symbol name in io80211_bindings.h; the record layouts are in io80211_wcl.h.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define RTWW_TU 1
#include "RTW89Wifi.h"
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>

#define super IO80211Controller
OSDefineMetaClassAndStructors(RTW89Wifi, IO80211Controller)

volatile UInt8 gRTWWSeen[RTWW_SEEN_SLOTS];

/* The step ring. See the comment on rtww_step in RTW89Wifi.h for why it exists and why it takes no lock. */
static volatile SInt32 gRTWWStepsWritten;
/* Debug flags, set through the user client without the command gate (RTWL_SEL_DEBUG). They start with the
 * receive handoff live; RTWL_DBG_RX_HOLD can still be set at run time to count received frames without handing
 * them to the system. gRTWWRxSeen counts every frame the radio delivered. */
static volatile UInt32 gRTWWDebug = 0;
static volatile SInt32 gRTWWRxSeen;
static struct rtwl_step_rec gRTWWSteps[RTWL_STEP_SLOTS];
static uint64_t now_ns(void);

void rtww_step(uint32_t step)
{
	const SInt32 n = OSIncrementAtomic(&gRTWWStepsWritten);	/* returns the value before the increment */
	struct rtwl_step_rec *r = &gRTWWSteps[(uint32_t)n % RTWL_STEP_SLOTS];
	r->step = step;
	r->when = now_ns();
	/* The sequence number goes last and is never zero, so a reader can tell a filled record from an empty slot
	 * and from one being overwritten underneath it. */
	OSSynchronizeIO();
	r->seq = (uint32_t)n + 1;
}

#include <kern/thread_call.h>
static thread_call_t gRTWWDog;
static const char *volatile gRTWWLast = "none";
static void rtww_dog_fire(thread_call_param_t, thread_call_param_t)
{
	panic("RTW89Wifi watchdog: no progress for 15 s after step \"%s\"", gRTWWLast);
}
void rtww_watchdog_step(const char *what)
{
	gRTWWLast = what;
	if (!gRTWWDog) gRTWWDog = thread_call_allocate_with_options(rtww_dog_fire, NULL, THREAD_CALL_PRIORITY_KERNEL_HIGH, 0);
	if (!gRTWWDog) return;
	uint64_t deadline; clock_interval_to_deadline(15, kSecondScale, &deadline);
	thread_call_enter_delayed(gRTWWDog, deadline);
}
void rtww_watchdog_stop(void)
{
	if (gRTWWDog) thread_call_cancel(gRTWWDog);
}

/* The options records of the logging family. Sizes and field positions are the ones the Wi-Fi family itself
 * uses when it builds its own log pipes; only the fields written below are known. */
#define RTWW_PIPE_OPTS_SIZE   0x350
#define RTWW_STREAM_OPTS_SIZE 0x358

static void put32(void *b, unsigned off, uint32_t v) { memcpy((uint8_t *)b + off, &v, 4); }
static void put64(void *b, unsigned off, uint64_t v) { memcpy((uint8_t *)b + off, &v, 8); }
static void putstr(void *b, unsigned off, const char *s) { strlcpy((char *)b + off, s, 0x100); }

static uint64_t now_ns(void)
{
	uint64_t t; clock_get_uptime(&t); absolutetime_to_nanoseconds(t, &t); return t;
}

/* ------------------------------------------------------------------------------------------------------------
 * The user client the daemon opens. Administrator only; every call runs on the driver's work queue.
 * ------------------------------------------------------------------------------------------------------------ */
class RTW89WifiClient : public IOUserClient {
	OSDeclareDefaultStructors(RTW89WifiClient)
public:
	bool initWithTask(task_t t, void *sid, UInt32 type, OSDictionary *p) APPLE_KEXT_OVERRIDE;
	bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
	IOReturn externalMethod(uint32_t sel, IOExternalMethodArguments *a, IOExternalMethodDispatch *d,
	                        OSObject *target, void *ref) APPLE_KEXT_OVERRIDE;
private:
	RTW89Wifi *fOwner;
};
OSDefineMetaClassAndStructors(RTW89WifiClient, IOUserClient)

bool RTW89WifiClient::initWithTask(task_t t, void *sid, UInt32 type, OSDictionary *p)
{
	if (IOUserClient::clientHasPrivilege(t, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) return false;
	fOwner = NULL;
	return IOUserClient::initWithTask(t, sid, type, p);
}

bool RTW89WifiClient::start(IOService *provider)
{
	fOwner = OSDynamicCast(RTW89Wifi, provider);
	return fOwner && IOUserClient::start(provider);
}

IOReturn RTW89WifiClient::clientClose(void)
{
	if (!isInactive()) terminate();
	return kIOReturnSuccess;
}

IOReturn RTW89WifiClient::externalMethod(uint32_t sel, IOExternalMethodArguments *a, IOExternalMethodDispatch *,
                                         OSObject *, void *)
{
	if (!fOwner) return kIOReturnNotReady;
	/* The step ring is read without the command gate on purpose: if the gate ever stops opening, this call is the
	 * only way the last step the driver reached can still reach a reader, and through it a file. It reads a plain
	 * ring, takes no lock and touches nothing else. */
	if (sel == RTWL_SEL_STEPS) return RTW89Wifi::ucSteps(a);
	if (sel == RTWL_SEL_DEBUG) {
		if (a->scalarInputCount >= 1) gRTWWDebug = (UInt32)a->scalarInput[0];
		if ((gRTWWDebug & RTWL_DBG_PORT_GO) && fOwner->fEther && !fOwner->fEtherRegistered) {
			fOwner->fEtherRegistered = true;
			RTWW_STEP("port: released by the reader, registering the network port");
			fOwner->fEther->registerService();
			RTWW_STEP("port: registerService returned");
		}
		if (a->scalarOutputCount >= 1) a->scalarOutput[0] = (uint64_t)(uint32_t)gRTWWRxSeen;
		if (a->scalarOutputCount >= 2) a->scalarOutput[1] = gRTWWDebug;
		return kIOReturnSuccess;
	}
	/* The two frame calls come about a thousand times a second in total. They touch only the frame rings, which
	 * have their own lock, so they never take the command gate: that gate sits on the family's global work queue,
	 * and polling it this hard is load every other Wi-Fi client of the system waits behind. */
	if (sel == RTWL_SEL_TX_POP) return fOwner->txPop(a);
	if (sel == RTWL_SEL_RX_PUSH) return fOwner->rxPush(a);
	if (!fOwner->fGate) return kIOReturnNotReady;
	return fOwner->fGate->runAction(RTW89Wifi::ucGated, (void *)(uintptr_t)sel, a);
}

IOReturn RTW89Wifi::ucSteps(IOExternalMethodArguments *a)
{
	struct rtwl_steps out;
	if (!a->structureOutput || a->structureOutputSize < sizeof(out)) return kIOReturnBadArgument;
	out.slots = RTWL_STEP_SLOTS;
	out.written = (uint32_t)gRTWWStepsWritten;
	memcpy(out.rec, gRTWWSteps, sizeof(out.rec));
	memcpy(a->structureOutput, &out, sizeof(out));
	a->structureOutputSize = sizeof(out);
	return kIOReturnSuccess;
}

/* ------------------------------------------------------------------------------------------------------------
 * Life cycle
 * ------------------------------------------------------------------------------------------------------------ */
bool RTW89Wifi::init(OSDictionary *d)
{
	if (!super::init(d)) return false;
	fBridge = NULL; fProviderWL = NULL; fOwnWL = NULL; fWorkQueue = NULL; fGate = NULL; fIface = NULL;
	fLogPipe = fLogStream = fDataPipe = fDataStream = fCCReporter = fFaultReporter = NULL;
	fLogPipeStarted = fDataPipeStarted = false;
	fHaveMac = false; fStarted = false; fFamilyUp = false; bzero(fMac, sizeof(fMac)); bzero(fStaMac, sizeof(fStaMac));
	fPendScan = false; fPendAssoc = RTWL_CMD_NONE; fScanTaken = false; fSeq = 0;
	fChildAlive = false; fStaleDowns = 0;
	fJoin = kJoinIdle; bzero(&fAssoc, sizeof(fAssoc)); bzero(&fLink, sizeof(fLink)); bzero(fJoinBssid, sizeof(fJoinBssid)); fLqmLast = 0; fLqmRxBase = 0;
	forgetKey();
	fRxBuf = NULL; bzero(fRxLen, sizeof(fRxLen)); fRxHead = fRxN = 0; fRxCallPending = false; fRxSrc = NULL;
	fTxBuf = NULL; bzero(fTxLen, sizeof(fTxLen)); fTxHead = fTxN = 0; fTxDrop = fTxOut = fRxIn = fRxDrop = 0;
	fBss = NULL; fBssN = 0; fPowerOn = true;
	fEther = NULL; fMedium = NULL; fRingLock = NULL; fEtherRegistered = false;
	return true;
}

void RTW89Wifi::free(void)
{
	/* Removing the source from its work loop waits for a delivery in progress, so nothing it touches is freed
	 * underneath it. */
	if (fRxSrc) { if (fOwnWL) fOwnWL->removeEventSource(fRxSrc); fRxSrc->release(); fRxSrc = NULL; }
	dropGate();
	if (fRxBuf) { IOFreeData(fRxBuf, RTWW_RXQ * RTWL_FRAME); fRxBuf = NULL; }
	if (fTxBuf) { IOFreeData(fTxBuf, RTWW_TXQ * RTWL_FRAME); fTxBuf = NULL; }
	if (fBss) { IOFreeData(fBss, RTWW_BSS_MAX * sizeof(struct rtww_beacon_msg)); fBss = NULL; }
	if (fEther) { fEther->release(); fEther = NULL; }
	if (fRingLock) { IOSimpleLockFree(fRingLock); fRingLock = NULL; }
	bzero(&fAssoc, sizeof(fAssoc)); forgetKey();
	super::free();
}

/* The command gate sits on the family's work queue, which outlives this driver; it must come off before this
 * object goes away, or the queue would run an event source whose owner is freed. */
void RTW89Wifi::dropGate(void)
{
	if (fGate) {
		if (fWorkQueue) fWorkQueue->removeEventSource(fGate);
		fGate->release(); fGate = NULL;
	}
}

void RTW89Wifi::state(const char *s)
{
	if (fBridge) fBridge->setProperty("rtww-state", s);
	IOLog("RTW89Wifi: %s\n", s);
}

unsigned RTW89Wifi::stage(void)
{
	/* How far start goes: 1 builds the logging objects and stops, 2 starts the controller only, 3 (the
	 * default) also publishes the interface. A number on the bridge overrides the personality, so a step can
	 * be chosen without rebuilding the driver. */
	unsigned v = 3;
	OSObject *o = copyProperty("rtww-stage");
	if (OSNumber *n = OSDynamicCast(OSNumber, o)) v = n->unsigned32BitValue();
	if (o) o->release();
	o = fBridge ? fBridge->copyProperty("rtww-stage") : NULL;
	if (OSNumber *n = OSDynamicCast(OSNumber, o)) v = n->unsigned32BitValue();
	if (o) o->release();
	return v;
}

/* CCPipe::startPipe (vtable slot 0x868 of every corecapture pipe class in 27.2). A driver is expected to call it on
 * each pipe right after making it; the factory does not. A data pipe that is never started has no notify timer, and
 * the first fault report the family completes then saves into it and dereferences NULL: a panic a few seconds after
 * the first Wi-Fi join. */
static bool rtww_start_pipe(OSObject *pipe)
{
	if (!pipe) return false;
	typedef uintptr_t (*start_fn)(OSObject *);
	start_fn f = (*(start_fn **)(void *)pipe)[0x868 / sizeof(void *)];
	return f && f(pipe) != 0;
}

bool RTW89Wifi::buildLogging(void)
{
	/* The family's start asks slot 432 for a fault reporter and stops the machine if there is none, and it
	 * stores slot 424's answer as its logger. Both must be real objects of the logging family, so they are
	 * built here the way the Wi-Fi family builds its own: a pipe, a stream on it, and for faults a reporter
	 * on a data stream. Any factory that refuses its options returns nothing and start is refused. */
	uint8_t *po = (uint8_t *)IOMallocZeroData(RTWW_PIPE_OPTS_SIZE);
	uint8_t *so = (uint8_t *)IOMallocZeroData(RTWW_STREAM_OPTS_SIZE);
	if (!po || !so) {
		if (po) IOFreeData(po, RTWW_PIPE_OPTS_SIZE);
		if (so) IOFreeData(so, RTWW_STREAM_OPTS_SIZE);
		return false;
	}
	/* log pipe and stream: the values of the family's own control-path log */
	put64(po, 0x10, 0x10000); put64(po, 0x18, 0x6666); put32(po, 0x20, 0x3e8);
	putstr(po, 0x24, "RTW89Wifi"); putstr(po, 0x124, "RTW89Wifi"); putstr(po, 0x244, "WiFi");
	put64(po, 0x224, 0x200200000ull);
	fLogPipe = rtww_cc_pipe(this, "com.nullmoth.RTW89Wifi", "RTW89Wifi", po);
	if (fLogPipe) {
		const uint64_t tag = 0x7373000000000006ull;
		OSData *extra = OSData::withBytes(&tag, sizeof(tag));
		put64(so, 0x08, (uint64_t)-1); put32(so, 0x08, 5); put64(so, 0x18, 3);
		*(uint16_t *)(so + 0x150) = 0x96;
		if (extra) memcpy(so + 0x148, &extra, sizeof(extra));
		strlcpy((char *)so + 0x58, "RTW89Wifi", 0xf0);
		fLogStream = rtww_cc_log_stream(fLogPipe, "RTW89Wifi", so);
		if (extra) extra->release();
		fLogPipeStarted = rtww_start_pipe(fLogPipe);
	}
	/* fault pipe, stream and reporter: the values a PCIe Wi-Fi driver uses for its crash log */
	bzero(po, RTWW_PIPE_OPTS_SIZE); bzero(so, RTWW_STREAM_OPTS_SIZE);
	put32(po, 0x00, 1); put32(po, 0x04, 2); put64(po, 0x08, 6); put64(po, 0x10, 0x40);
	putstr(po, 0x24, "RTW89Wifi"); putstr(po, 0x124, "RTW89Wifi-fault"); putstr(po, 0x244, "WiFi");
	fDataPipe = rtww_cc_pipe(this, "com.nullmoth.RTW89Wifi", "RTW89Wifi-fault", po);
	if (fDataPipe) {
		put32(so, 0x00, 1); put64(so, 0x08, (uint64_t)-1);
		fDataStream = rtww_cc_data_stream(fDataPipe, "RTW89Wifi-fault", so);
		fDataPipeStarted = rtww_start_pipe(fDataPipe);
		/* a fault reporter over a data pipe that did not start would panic on its first report: none at all is safe */
		if (!fDataPipeStarted && fDataStream) { fDataStream->release(); fDataStream = NULL; }
	}
	if (fDataStream && fOwnWL) fCCReporter = rtww_cc_fault_reporter(fDataStream, fOwnWL);
	if (fCCReporter) fFaultReporter = rtww_fault_reporter(fCCReporter);
	IOFreeData(po, RTWW_PIPE_OPTS_SIZE); IOFreeData(so, RTWW_STREAM_OPTS_SIZE);
	if (fBridge) {
		fBridge->setProperty("rtww-log-pipe", fLogPipe != NULL); fBridge->setProperty("rtww-log-stream", fLogStream != NULL);
		fBridge->setProperty("rtww-fault-pipe", fDataPipe != NULL); fBridge->setProperty("rtww-fault-stream", fDataStream != NULL);
		fBridge->setProperty("rtww-fault-reporter", fFaultReporter != NULL);
		fBridge->setProperty("rtww-log-pipe-started", fLogPipeStarted);
		fBridge->setProperty("rtww-fault-pipe-started", fDataPipeStarted);
	}
	return fLogStream && fFaultReporter;
}

void RTW89Wifi::releaseLogging(void)
{
	/* reverse order of construction: each object holds the one before it */
	if (fFaultReporter) { fFaultReporter->release(); fFaultReporter = NULL; }
	if (fCCReporter)    { fCCReporter->release();    fCCReporter = NULL; }
	if (fDataStream)    { fDataStream->release();    fDataStream = NULL; }
	if (fLogStream)     { fLogStream->release();     fLogStream = NULL; }
	if (fDataPipe)      { fDataPipe->release();      fDataPipe = NULL; }
	if (fLogPipe)       { fLogPipe->release();       fLogPipe = NULL; }
}

bool RTW89Wifi::start(IOService *provider)
{
	if (!provider || fStarted) return false;
	fBridge = provider;

	/* The radio's permanent address is published by the bridge once the daemon has read it from the chip.
	 * Until then there is nothing to present; the bridge registers again when the address arrives and this
	 * driver is matched a second time. */
	OSObject *o = provider->copyProperty(RTWB_MAC_PROPERTY);
	OSData *mac = OSDynamicCast(OSData, o);
	if (mac && mac->getLength() == 6 && rtwb_metadata_mac_valid((const uint8_t *)mac->getBytesNoCopy())) {
		memcpy(fMac, mac->getBytesNoCopy(), 6); fHaveMac = true;
	}
	if (o) o->release();
	if (!fHaveMac) { state("waiting for the radio's address"); return false; }

	const unsigned st = stage();
	if (st == 0) { state("stage 0: not starting"); return false; }

	/* The base network class compares this driver's work loop with the provider's and, when they differ,
	 * asks the work loop for its thread. The family's work queue has none, so the work loop handed to the
	 * base class is always an ordinary one: the provider's, or our own. */
	fOwnWL = IOWorkLoop::workLoop();
	fProviderWL = provider->getWorkLoop();
	if (!fProviderWL) fProviderWL = fOwnWL;
	fWorkQueue = rtww_work_queue();
	if (!fOwnWL || !fProviderWL || !fWorkQueue) { state("no work loop"); return false; }
	if ((void *)getWorkLoop() == (void *)fWorkQueue) { state("work loop would be the family queue"); return false; }

	if (!buildLogging()) { releaseLogging(); state("logging objects refused"); return false; }
	if (st == 1) { releaseLogging(); state("stage 1: logging objects built, stopping"); return false; }

	fGate = IOCommandGate::commandGate(this);
	if (!fGate || fWorkQueue->addEventSource(fGate) != kIOReturnSuccess) {
		if (fGate) { fGate->release(); fGate = NULL; }
		releaseLogging(); state("no command gate"); return false;
	}
	fTxBuf = (uint8_t *)IOMallocZeroData(RTWW_TXQ * RTWL_FRAME);
	fRxBuf = (uint8_t *)IOMallocZeroData(RTWW_RXQ * RTWL_FRAME);
	fRxSrc = IOInterruptEventSource::interruptEventSource(this, rxDeliverEvent);
	if (fRxSrc && fOwnWL->addEventSource(fRxSrc) != kIOReturnSuccess) { fRxSrc->release(); fRxSrc = NULL; }
	fBss = (struct rtww_beacon_msg *)IOMallocZeroData(RTWW_BSS_MAX * sizeof(struct rtww_beacon_msg));
	fRingLock = IOSimpleLockAlloc();
	if (!fTxBuf || !fBss || !fRxBuf || !fRxSrc || !fRingLock) { dropGate(); releaseLogging(); state("no memory"); return false; }

	state("entering the family's start");
	RTWW_STEP("calling the family start");
	if (!super::start(provider)) {
		/* The family keeps the logger it was handed, so the logging objects stay alive after a refusal. */
		dropGate();
		state("the family refused the controller");
		return false;
	}
	RTWW_STEP("the family start returned");
	fFamilyUp = true;
	fStarted = true;
	state("controller started");
	RTWW_STEP("controller state recorded");

	if (st >= 3) publishInterface();
	if (fIface) publishEther();
	RTWW_STEP("registering the controller");
	registerService();
	RTWW_STEP("controller registered");
	/* The driver is ready: tell the family, as a driver does after powering on. */
	if (fIface) { RTWW_STEP("announcing the driver available"); postAvailable(true); post(1, NULL, 0); }
	/* Then the classic port goes to the network stack; its attach binds the Wi-Fi interface to the BSD interface
	 * and makes the Wi-Fi interface public (RTW89WifiEther::attachToDataLinkLayer). */
	/* Test build: the network port waits for the step reader (RTWL_DBG_PORT_GO through RTWL_SEL_DEBUG). */
	if (fEther) RTWW_STEP("network port built; held until the reader releases it");
	/* The diagnostic watchdog stands down as soon as the start is complete. It used to stay armed through a 20 s sleep
	 * while its own period is 15 s, so it fired on a healthy start and looked like a freeze. */
	if (RTWW_STEP_MS) { rtww_watchdog_stop(); IOLog("RTW89Wifi step: bring-up finished, watchdog off\n"); }
	return true;
}

void RTW89Wifi::publishInterface(void)
{
	/* Order the family expects: construct, plain init, role and number, attach,
	 * the controller's own bookkeeping (slot 441), then the interface's start with the registration record. */
	RTW89WifiInterface *i = OSTypeAlloc(RTW89WifiInterface);
	RTWW_STEP("interface allocated");
	if (!i) { state("interface: no memory"); return; }
	if (!i->init()) { i->release(); state("interface: init refused"); return; }
	RTWW_STEP("interface init done");
	rtww_set_role(i, 1);
	rtww_set_id(i, 0);
	RTWW_STEP("interface role and id set");
	i->fCtl = this;
	if (!i->attach(this)) { i->release(); state("interface: attach refused"); return; }
	RTWW_STEP("interface attached to the controller");
	if (!attachInterface(i, this)) { i->detach(this); i->release(); state("interface: the family's attach refused"); return; }
	RTWW_STEP("family attachInterface done");
	fIface = i;
	if (!i->startWithController(this)) {
		fIface = NULL;
		detachInterface(i, false);
		i->detach(this); i->release();
		state("interface: start or registration refused");
		return;
	}
	state("interface registered");
}

/* The classic network port. Built on the controller's attach (createInterface below), not yet registered: the
 * network stack attaches it only when start registers it, after the driver is announced available. */
void RTW89Wifi::publishEther(void)
{
	OSDictionary *md = OSDictionary::withCapacity(1);
	IONetworkMedium *m = IONetworkMedium::medium(kIOMediumIEEE80211, 54000000);
	if (md && m) {
		IONetworkMedium::addMedium(md, m);
		if (publishMediumDictionary(md)) { setSelectedMedium(m); setCurrentMedium(m); fMedium = m; }
	}
	if (m) m->release();
	if (md) md->release();
	RTWW_STEP("port: medium published, attaching the network port");
	IONetworkInterface *ni = NULL;
	if (!IONetworkController::attachInterface(&ni, false) || !ni) { state("network port: attach refused"); return; }
	fEther = OSDynamicCast(RTW89WifiEther, ni);
	if (!fEther) { ni->release(); state("network port: wrong class"); return; }
	RTWW_STEP("port: attached, setting link status");
	setLinkStatus(kIONetworkLinkValid, fMedium);
	rtww_step(RTWL_STEP_PORT_CREATED);
	RTWW_STEP("port: created");
}

IONetworkInterface *RTW89Wifi::createInterface(void)
{ RTWW_TRACE("RTW89Wifi::createInterface");
	if (!fIface) return NULL;
	RTW89WifiEther *e = OSTypeAlloc(RTW89WifiEther);
	if (e && !e->initWith(this, fIface)) { e->release(); return NULL; }
	return e;
}

IOReturn RTW89Wifi::enable(IONetworkInterface *)                    { RTWW_TRACE("RTW89Wifi::enable(port)"); return kIOReturnSuccess; }
IOReturn RTW89Wifi::disable(IONetworkInterface *)                   { RTWW_TRACE("RTW89Wifi::disable(port)"); return kIOReturnSuccess; }
IOReturn RTW89Wifi::setPromiscuousMode(bool)                        { return kIOReturnSuccess; }
IOReturn RTW89Wifi::setMulticastMode(bool)                          { return kIOReturnSuccess; }
IOReturn RTW89Wifi::setMulticastList(IOEthernetAddress *, UInt32)   { return kIOReturnSuccess; }

/* One frame from the system. Called on whatever thread is sending, without the command gate; the frame is copied
 * into the daemon's ring under the ring lock and the mbuf is freed here either way. */
UInt32 RTW89Wifi::outputPacket(mbuf_t m, void *)
{
	if (!m) return kIOReturnOutputDropped;
	RTWW_STEP_FIRST(RTWL_STEP_TX_IN, 16);
	const size_t n = mbuf_pkthdr_len(m);
	bool ok = false;
	if (n >= 14 && n <= RTWL_FRAME && fTxBuf && fRingLock) {
		IOSimpleLockLock(fRingLock);
		if (fJoin == kJoinUp && fTxN < RTWW_TXQ) {
			const uint32_t slot = (fTxHead + fTxN) % RTWW_TXQ;
			if (mbuf_copydata(m, 0, n, fTxBuf + slot * RTWL_FRAME) == 0) { fTxLen[slot] = (uint16_t)n; fTxN++; ok = true; }
		}
		IOSimpleLockUnlock(fRingLock);
	}
	freePacket(m);
	if (!ok) { fTxDrop++; return kIOReturnOutputDropped; }
	RTWW_STEP_FIRST(RTWL_STEP_TX_COPIED, 16);
	return kIOReturnOutputSuccess;
}

/* The port follows the link: on the way up it takes the chip's own address back (see setMacAddress), then reads
 * active, and the Wi-Fi interface reads running. */
void RTW89Wifi::setPortLink(bool up)
{
	if (fEther && fEther->getIfnet() && up) {
		static const uint8_t zero[6] = { 0 };
		const uint8_t *mac = memcmp(fLink.mac, zero, 6) ? fLink.mac : fMac;
		const errno_t e = ifnet_set_lladdr(fEther->getIfnet(), mac, 6);
		if (fBridge) fBridge->setProperty("rtww-lladdr", e == 0 ? "chip" : "refused");
	}
	if (up) setLinkStatus(kIONetworkLinkValid | kIONetworkLinkActive, fMedium,
	                      (UInt64)(fLink.rate_mbps ? fLink.rate_mbps : 144) * 1000000ULL);
	else    setLinkStatus(kIONetworkLinkValid, fMedium);
	if (fIface && fIface->fRegistered) fIface->setRunningState(up);
}

void RTW89Wifi::stop(IOService *provider)
{ RTWW_TRACE("RTW89Wifi::stop");
	state("stopped");
	fStarted = false;
	super::stop(provider);
}

IOWorkLoop *RTW89Wifi::getWorkLoop(void) const
{ RTWW_TRACE_HOT("RTW89Wifi::getWorkLoop");
	/* Before the family start returns, the provider's loop: the base network class asks a different loop for its
	 * thread, and the family's work queue has none. After it, the family's work queue, as the family's
	 * own getWorkLoop answers: the network-stack
	 * attach builds its gate on this loop and must share it with the Skywalk queues, which live on the work queue. */
	if (fFamilyUp && fWorkQueue) return fWorkQueue;
	return fProviderWL ? fProviderWL : super::getWorkLoop();
}

IOReturn RTW89Wifi::getHardwareAddress(IOEthernetAddress *a)
{ RTWW_TRACE("RTW89Wifi::getHardwareAddress");
	if (!a) return kIOReturnBadArgument;
	if (!fHaveMac) return kIOReturnNoDevice;
	memcpy(a->bytes, fMac, 6);
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::newUserClient(task_t t, void *sid, UInt32 type, OSDictionary *p, IOUserClient **h)
{ RTWW_TRACE("RTW89Wifi::newUserClient");
	RTW89WifiClient *c = OSTypeAlloc(RTW89WifiClient);
	if (!c || !c->initWithTask(t, sid, type, p)) { if (c) c->release(); return kIOReturnNotPrivileged; }
	if (!c->attach(this) || !c->start(this)) { c->detach(this); c->release(); return kIOReturnError; }
	*h = c;
	return kIOReturnSuccess;
}

/* The family's own versions of these two answer nothing; a driver supplies the queue. */
uintptr_t RTW89Wifi::createWorkQueue(void) { RTWW_TRACE("RTW89Wifi::createWorkQueue"); return fWorkQueue != NULL; }
uintptr_t RTW89Wifi::getWorkQueue(void) const { RTWW_TRACE_HOT("RTW89Wifi::getWorkQueue"); return (uintptr_t)fWorkQueue; }

/* The family asks for up to three log pipes and skips each one that is absent. */
uintptr_t RTW89Wifi::getLogPipes(CCPipe **a, CCPipe **b, CCPipe **c)
{ RTWW_TRACE_HOT("RTW89Wifi::getLogPipes");
	if (a) *a = NULL;
	if (b) *b = NULL;
	if (c) *c = NULL;
	return 0;
}

/* ------------------------------------------------------------------------------------------------------------
 * The controller's own required requests
 * ------------------------------------------------------------------------------------------------------------ */
#define RTWW_HAVE_isCommandProhibited
#define RTWW_HAVE_handleCardSpecific
#define RTWW_HAVE_getDRIVER_VERSION
#define RTWW_HAVE_getHARDWARE_VERSION
#define RTWW_HAVE_getCARD_CAPABILITIES
#define RTWW_HAVE_getPOWER
#define RTWW_HAVE_setPOWER
#define RTWW_HAVE_getCOUNTRY_CODE
#define RTWW_HAVE_setCOUNTRY_CODE
#define RTWW_HAVE_setGET_DEBUG_INFO
#define RTWW_HAVE_getLogger
#define RTWW_HAVE_getFaultReporterFromDriver

struct rtww_version_data { uint32_t version; uint16_t len; char text[0x100]; } __attribute__((packed));
struct rtww_capability_data { uint32_t version; uint8_t cap[24]; };
struct rtww_power_data { uint32_t version; uint32_t num_radios; uint32_t state[4]; };
struct rtww_country_data { uint32_t version; char cc[3]; } __attribute__((packed));
static_assert(sizeof(struct rtww_capability_data) == 0x1c, "capability record");

static void version_text(struct rtww_version_data *v, const char *s)
{
	v->version = 1;
	size_t n = strlcpy(v->text, s, sizeof(v->text));
	v->len = (uint16_t)(n >= sizeof(v->text) ? sizeof(v->text) - 1 : n);
}

bool RTW89Wifi::isCommandProhibited(int) { RTWW_TRACE("RTW89Wifi::isCommandProhibited"); return false; }

IOReturn RTW89Wifi::handleCardSpecific(IO80211SkywalkInterface *, unsigned long, void *, bool) { RTWW_TRACE("RTW89Wifi::handleCardSpecific"); return kIOReturnUnsupported; }

IOReturn RTW89Wifi::getDRIVER_VERSION(IO80211SkywalkInterface *, apple80211_version_data *out)
{ RTWW_TRACE("RTW89Wifi::getDRIVER_VERSION");
	if (!out) return kIOReturnBadArgument;
	version_text((struct rtww_version_data *)out, "RTW89Wifi " RTWW_VERSION " (rtw89)");
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::getHARDWARE_VERSION(IO80211SkywalkInterface *, apple80211_version_data *out)
{ RTWW_TRACE("RTW89Wifi::getHARDWARE_VERSION");
	if (!out) return kIOReturnBadArgument;
	version_text((struct rtww_version_data *)out, "vendorid: 0x10ec\ndeviceid: 0x8922\nchipnum: 0x8922\nbus: 0x1\n");
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::getCARD_CAPABILITIES(IO80211SkywalkInterface *, apple80211_capability_data *out)
{ RTWW_TRACE("RTW89Wifi::getCARD_CAPABILITIES");
	/* Only what the daemon really does is claimed: TKIP and AES-CCMP ciphers (bits 1-3), short slot time
	 * and short preamble (9, 10), WPA and WPA2 (13-15), and WMM (17). Nothing for access point mode,
	 * peer-to-peer links or the newer features whose bits this driver cannot back with behaviour. */
	if (!out) return kIOReturnBadArgument;
	struct rtww_capability_data *c = (struct rtww_capability_data *)out;
	bzero(c, sizeof(*c));
	c->version = 1;
	c->cap[0] = 0x0e; c->cap[1] = 0xe6; c->cap[2] = 0x02;
	/* Bit 46: the driver reports the end of every scan with a scan-done event. The system's Wi-Fi library waits
	 * for that event after starting a live scan only when this bit is set; without it the library reads the
	 * results at once, is told the scan is still running, and the scan fails, so no network is ever listed.
	 * The driver does report it (scanFinished). */
	c->cap[5] = 0x40;
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::getPOWER(IO80211SkywalkInterface *, apple80211_power_data *out)
{ RTWW_TRACE("RTW89Wifi::getPOWER");
	if (!out) return kIOReturnBadArgument;
	struct rtww_power_data *p = (struct rtww_power_data *)out;
	p->num_radios = 1; p->state[0] = fPowerOn ? 1 : 0;
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::setPOWER(IO80211SkywalkInterface *, apple80211_power_data *in)
{ RTWW_TRACE("RTW89Wifi::setPOWER");
	/* Off means "drop the link and stop scanning"; the daemon powers the chip only while it has work. */
	if (!in) return kIOReturnBadArgument;
	const bool on = ((struct rtww_power_data *)in)->state[0] != 0;
	if (!on && fPowerOn) { fPendScan = false; requestLeave(); forgetKey(); }
	if (on != fPowerOn) postAvailable(on);
	fPowerOn = on;
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::getCOUNTRY_CODE(IO80211SkywalkInterface *, apple80211_country_code_data *out)
{ RTWW_TRACE("RTW89Wifi::getCOUNTRY_CODE");
	if (!out) return kIOReturnBadArgument;
	struct rtww_country_data *c = (struct rtww_country_data *)out;
	c->cc[0] = 'U'; c->cc[1] = 'S'; c->cc[2] = 0;
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::setCOUNTRY_CODE(IO80211SkywalkInterface *, apple80211_country_code_data *) { RTWW_TRACE("RTW89Wifi::setCOUNTRY_CODE"); return kIOReturnSuccess; }
IOReturn RTW89Wifi::setGET_DEBUG_INFO(IO80211SkywalkInterface *, apple80211_debug_command *) { RTWW_TRACE("RTW89Wifi::setGET_DEBUG_INFO"); return 22; }
uintptr_t RTW89Wifi::getLogger(void) const { RTWW_TRACE_HOT("RTW89Wifi::getLogger"); return (uintptr_t)fLogStream; }
uintptr_t RTW89Wifi::getFaultReporterFromDriver(void) { RTWW_TRACE_HOT("RTW89Wifi::getFaultReporterFromDriver"); return (uintptr_t)fFaultReporter; }

/* ------------------------------------------------------------------------------------------------------------
 * Events to the family
 * ------------------------------------------------------------------------------------------------------------ */
void RTW89Wifi::post(unsigned msg, void *data, unsigned long len)
{
	if (fIface && fIface->fRegistered) rtww_post(this, fIface, msg, data, len, true);
}

/* The family marks a driver available only from this message: 0x37 with a 0xF8-byte record whose +0x08 is non-zero
 * (the family refuses any other length). Until then every request runs with isDriverAvailable=0 and Wi-Fi power
 * reads "forced" off. */
void RTW89Wifi::postAvailable(bool on)
{
	uint8_t rec[0xf8]; bzero(rec, sizeof(rec));
	const uint32_t kind = 3, avail = on ? 1 : 0, why = on ? 0xe0821803u : 0xe0821804u;
	memcpy(rec + 0x00, &kind, 4); memcpy(rec + 0x08, &avail, 4); memcpy(rec + 0x10, &why, 4);
	post(0x37, rec, sizeof(rec));
}

/* The family leaves a network on its own ("missed beacons timeout") once two ages
 * both pass 60 s: the time since a link-quality report said beacons were heard, and the time since one said frames
 * were received. Only the driver's link-quality report (event 0x27, 0x250 bytes)
 * refreshes them, and this driver never sent one, so every link was dropped about a minute after it came up.
 * Fields the handler reads: +0x00 byte valid / +0x04 RSSI; +0x230 and +0x231 both non-zero = the counters below are
 * valid; +0x80 non-zero with +0x78 non-zero = beacons heard; +0x74 non-zero = frames received. The daemon hands this
 * driver only frames from the joined access point, so their count since the last report stands for both. */
void RTW89Wifi::postLqm(void)
{
	if (fJoin != kJoinUp) return;
	const uint64_t now = now_ns();
	if (fLqmLast && now - fLqmLast < 5000000000ULL) return;
	const uint32_t seen = (uint32_t)gRTWWRxSeen, heard = fLqmLast ? seen - fLqmRxBase : 0;
	fLqmLast = now; fLqmRxBase = seen;
	uint8_t rec[0x250]; bzero(rec, sizeof(rec));
	const int32_t rssi = fLink.rssi;
	rec[0x00] = 1; memcpy(rec + 0x04, &rssi, 4);
	rec[0x230] = 1; rec[0x231] = 1;
	if (heard) { rec[0x80] = 1; memcpy(rec + 0x78, &heard, 4); memcpy(rec + 0x74, &heard, 4); }
	post(0x27, rec, sizeof(rec));
}

void RTW89Wifi::postLink(bool up, const uint8_t bssid[6])
{
	struct rtww_link_event e; bzero(&e, sizeof(e));
	memcpy(e.bssid, bssid, 6); e.up = up ? 1 : 0; e.reason = 0xff;
	post(RTWW_M_WCL_LINK_STATUS, &e, sizeof(e));
}

void RTW89Wifi::postConnect(uint16_t status, uint16_t detail, const uint8_t bssid[6])
{
	struct rtww_connect_event e; bzero(&e, sizeof(e));
	e.status = status; e.detail = detail;
	memcpy(e.tried[0].bssid, bssid, 6); e.tried[0].time = now_ns();
	post(RTWW_M_WCL_CONNECT_COMPLETE, &e, sizeof(e));
}

void RTW89Wifi::linkUp(const struct rtwl_link *l)
{
	/* The daemon reports a link only when authentication, association and the key exchange are all done, so
	 * the family is told each of those steps finished, in the order a native driver reports them. */
	fLink = *l; fJoin = kJoinUp; fLqmLast = 0;
	/* The port is up, on the chip's address, before the family hears of the link, so whatever the system starts
	 * on the link (DHCP first) finds a port that can carry it. */
	setPortLink(true);
	const uint64_t t = now_ns();
	struct rtww_assoc_event a; bzero(&a, sizeof(a));
	a.status = 0; a.detail = 0xffff; a.is_auth = 1; memcpy(a.bssid, l->bssid, 6); a.auth_time = t;
	post(RTWW_M_WCL_AUTH_ASSOC, &a, sizeof(a));
	rtww_step(RTWL_STEP_AUTH_POSTED);
	a.is_auth = 0; a.assoc_time = t;
	post(RTWW_M_WCL_AUTH_ASSOC, &a, sizeof(a));
	rtww_step(RTWL_STEP_ASSOC_POSTED);
	struct rtww_first_beacon_event b; bzero(&b, sizeof(b));
	b.detail = 0xffff; memcpy(b.bssid, l->bssid, 6);
	post(RTWW_M_WCL_FIRST_BEACON, &b, sizeof(b));
	rtww_step(RTWL_STEP_BEACON_POSTED);
	postLink(true, l->bssid);
	rtww_step(RTWL_STEP_LINK_POSTED);
	postConnect(0, 0xffff, l->bssid);
	rtww_step(RTWL_STEP_CONNECT_POSTED);
	if (fBridge) fBridge->setProperty("rtww-link", "up");
	rtww_step(RTWL_STEP_LINK_UP_DONE);
}

void RTW89Wifi::linkDown(const char *why)
{
	const int was = fJoin;
	uint8_t bssid[6]; memcpy(bssid, was == kJoinUp ? fLink.bssid : fJoinBssid, 6);
	/* Frames waiting for the daemon are dropped; received ones still in the ring are dropped by delivery itself,
	 * which hands frames on only while the link is up (resetting that ring here could race the delivery thread). */
	fJoin = kJoinIdle;
	if (fRingLock) { IOSimpleLockLock(fRingLock); fTxN = 0; IOSimpleLockUnlock(fRingLock); }
	if (was == kJoinUp) setPortLink(false);
	bzero(&fLink, sizeof(fLink));
	rtww_step(RTWL_STEP_LINK_DOWN);
	if (was == kJoinUp) postLink(false, bssid);
	else if (was == kJoinPending) postConnect(RTWW_JOIN_STATUS_HANDSHAKE_FAILED, 0x3ed, bssid);
	if (fBridge) fBridge->setProperty("rtww-link", why);
}

void RTW89Wifi::requestLeave(void)
{
	rtww_step(RTWL_STEP_LEAVE_ASKED);
	fPendAssoc = RTWL_CMD_DISASSOC; fSeq++;
	linkDown("leave requested");
}

/* ------------------------------------------------------------------------------------------------------------
 * Requests from the interface
 * ------------------------------------------------------------------------------------------------------------ */
IOReturn RTW89Wifi::requestScan(void)
{
	if (!fPowerOn) return kIOReturnOffline;
	fPendScan = true; fScanTaken = false; fSeq++;
	return kIOReturnSuccess;
}

void RTW89Wifi::abortScan(void)
{
	/* A scan the daemon has not taken yet is dropped and reported finished; one already on the air finishes
	 * by itself and is reported then. */
	if (fPendScan && !fScanTaken) { fPendScan = false; scanFinished(0); }
}

/* A finished scan is reported twice, as the system's own drivers do: the Wi-Fi family's event (0xed) and the
 * classic scan-done event (0x0a). airportd finishes a live scan only on the second; without it every scan it
 * starts times out and the family answers the next one "busy". */
void RTW89Wifi::scanFinished(uint32_t status)
{
	post(RTWW_M_WCL_SCAN_DONE, &status, sizeof(status));
	post(RTWW_M_SCAN_DONE, &status, sizeof(status));
}

void RTW89Wifi::storeKey(const uint8_t *key)
{
	uint32_t len; memcpy(&len, key + RTWW_KEY_LEN, 4);
	if (len == 0 || len > RTWW_KEY_MAX) return;
	bzero(fStoredKey, sizeof(fStoredKey));
	memcpy(fStoredKey, key, RTWW_KEY_OCTETS + len);
	rtww_kept_key_fresh(&fKept, len);
}

void RTW89Wifi::forgetKey(void)
{
	bzero(fStoredKey, sizeof(fStoredKey));
	rtww_kept_key_fresh(&fKept, 0);
}

IOReturn RTW89Wifi::requestJoin(const uint8_t *req)
{
	if (!fPowerOn) return kIOReturnOffline;
	uint32_t slen, count, klen;
	memcpy(&slen, req + RTWW_ASSOC_SSID_LEN, 4); if (slen > 32) slen = 32;
	memcpy(&count, req + RTWW_ASSOC_CAND_COUNT, 4);
	const uint8_t *key = req + RTWW_ASSOC_KEY;
	memcpy(&klen, key + RTWW_KEY_LEN, 4);
	if (klen == 0 || klen > RTWW_KEY_MAX) {
		/* The request carries no key: the kept one is used, for its own network only. A fresh key takes the name of
		 * the network this join names; after that a join to any other name gets no key at all. Without this a join
		 * to a second network, or to an open one, went out with the first network's key. */
		if (rtww_kept_key_for(&fKept, req + RTWW_ASSOC_SSID, slen, RTWW_KEY_MAX)) {
			key = fStoredKey; klen = fKept.key_len;
		} else {
			klen = 0;
		}
	}
	if (klen > RTWW_KEY_MAX) klen = 0;

	bzero(&fAssoc, sizeof(fAssoc)); bzero(fJoinBssid, sizeof(fJoinBssid));
	fAssoc.seq = ++fSeq; fAssoc.raw_len = sizeof(fAssoc.raw);
	memcpy(fAssoc.raw + RTWL_ASSOC_SSID_LEN, &slen, 4);
	memcpy(fAssoc.raw + RTWL_ASSOC_SSID, req + RTWW_ASSOC_SSID, slen);
	if (count >= 1) {
		memcpy(fJoinBssid, req + RTWW_ASSOC_CAND + RTWW_ASSOC_CAND_BSSID, 6);
		memcpy(fAssoc.raw + RTWL_ASSOC_BSSID, fJoinBssid, 6);
	}
	memcpy(fAssoc.raw + RTWL_ASSOC_STA_ADDR, fStaMac, 6);
	if (klen) memcpy(fAssoc.key_raw, key, RTWL_KEY_OCTETS + klen);
	fAssoc.key_len = klen;
	if (fJoin == kJoinUp) linkDown("new join requested");
	fPendAssoc = RTWL_CMD_ASSOC; fJoin = kJoinPending;
	if (fBridge) fBridge->setProperty("rtww-link", "join requested");
	rtww_step(RTWL_STEP_JOIN_QUEUED);
	return kIOReturnSuccess;
}

IOReturn RTW89Wifi::currentBss(struct rtww_beacon_msg *out)
{
	if (fJoin != kJoinUp) return kIOReturnNotReady;
	for (unsigned i = 0; i < fBssN; i++)
		if (!memcmp(fBss[i].meta.bssid, fLink.bssid, 6)) { memcpy(out, &fBss[i], sizeof(*out)); return kIOReturnSuccess; }
	/* not in the last scan: answer from the link record alone */
	bzero(out, sizeof(*out));
	out->meta.chanspec = rtww_chanspec_20mhz(fLink.channel, 0);
	out->meta.channel = (uint8_t)fLink.channel;
	out->meta.ssid_len = fLink.ssid_len > 32 ? 32 : fLink.ssid_len;
	memcpy(out->meta.ssid, fLink.ssid, out->meta.ssid_len);
	memcpy(out->meta.bssid, fLink.bssid, 6);
	out->meta.rssi = fLink.rssi;
	out->meta.flags = RTWW_BEACON_F_SSID | RTWW_BEACON_F_RSSI | RTWW_BEACON_F_ON_CHANNEL;
	return kIOReturnSuccess;
}

/* ------------------------------------------------------------------------------------------------------------
 * The daemon's seven selectors
 * ------------------------------------------------------------------------------------------------------------ */
IOReturn RTW89Wifi::ucGated(OSObject *o, void *sel, void *a, void *, void *)
{
	return ((RTW89Wifi *)o)->uc((uint32_t)(uintptr_t)sel, (IOExternalMethodArguments *)a);
}

void RTW89Wifi::scanRecord(const struct rtwl_bss_rec *b, size_t have)
{
	struct rtww_beacon_msg *m = fBssN < RTWW_BSS_MAX ? &fBss[fBssN] : &fBss[RTWW_BSS_MAX - 1];
	bzero(m, sizeof(*m));
	uint32_t il = b->ie_len;
	if (il > sizeof(b->ie)) il = sizeof(b->ie);
	if (il > have) il = (uint32_t)have;
	/* The elements go to the family as a real beacon carries them. The daemon's record has no supported-rates
	 * element, which every real beacon has, so one (and the extended one past eight rates) is built from the
	 * record's rates when missing; and the chain is cut at its last whole element, so the family never parses
	 * an element that runs past the end. A native driver that passes traffic on this family drops
	 * any beacon whose chain does not parse. */
	uint32_t o = 0;
	bool haveRates = false;
	for (uint32_t p = 0; p + 2 <= il && p + 2 + b->ie[p + 1] <= il; p += 2 + b->ie[p + 1]) if (b->ie[p] == 1) haveRates = true;
	if (!haveRates && b->nrates) {
		const uint8_t nr = b->nrates > 15 ? 15 : b->nrates;
		const bool g24 = b->channel != 0 && b->channel < 15;
		uint8_t enc[15];
		for (uint8_t i = 0; i < nr; i++) {
			/* 500 kb/s units (the record's 5 means 5.5 Mb/s); the mandatory rates carry the basic bit 0x80 */
			const uint8_t r = b->rates[i];
			const uint8_t u = r == 5 ? 11 : (uint8_t)(r * 2);
			const bool basic = g24 ? (r == 1 || r == 2 || r == 5 || r == 11) : (r == 6 || r == 12 || r == 24);
			enc[i] = (uint8_t)(u | (basic ? 0x80 : 0));
		}
		const uint8_t first = nr > 8 ? 8 : nr;
		m->ie[o++] = 1; m->ie[o++] = first; memcpy(m->ie + o, enc, first); o += first;
		if (nr > first) { m->ie[o++] = 50; m->ie[o++] = (uint8_t)(nr - first); memcpy(m->ie + o, enc + first, nr - first); o += nr - first; }
	}
	uint32_t whole = 0;
	while (whole + 2 <= il && whole + 2 + b->ie[whole + 1] <= il) whole += 2 + b->ie[whole + 1];
	if (o + whole > sizeof(m->ie)) whole = 0;	/* cannot happen: 0x800 octets hold 1024 + 20 */
	memcpy(m->ie + o, b->ie, whole);
	il = o + whole;
	m->meta.ie_len = il;
	m->meta.chanspec = rtww_chanspec_20mhz(b->channel, 0);
	m->meta.channel = (uint8_t)b->channel;
	m->meta.ssid_len = b->ssid_len > 32 ? 32 : b->ssid_len;
	memcpy(m->meta.ssid, b->ssid, m->meta.ssid_len);
	memcpy(m->meta.bssid, b->bssid, 6);
	m->meta.rssi = b->rssi; m->meta.noise = b->noise;
	m->meta.beacon_interval = b->beacon_int; m->meta.capability = b->cap;
	m->meta.flags = RTWW_BEACON_F_SSID | RTWW_BEACON_F_RSSI | RTWW_BEACON_F_ON_CHANNEL | RTWW_BEACON_F_FROM_BEACON |
	                (b->noise ? RTWW_BEACON_F_NOISE : 0);
	if (fBssN < RTWW_BSS_MAX) fBssN++;
	post(RTWW_M_WCL_SCAN_RESULT, m, sizeof(m->meta) + il);
}

IOReturn RTW89Wifi::uc(uint32_t sel, IOExternalMethodArguments *a)
{
	switch (sel) {
	case RTWL_SEL_GET_COMMAND: {
		struct rtwl_cmd c; bzero(&c, sizeof(c));
		postLqm();	/* the daemon asks about every 100 ms: the report rides on it, at most once per 5 s */
		if (!a->structureOutput || a->structureOutputSize < sizeof(c)) return kIOReturnBadArgument;
		if (fPendAssoc != RTWL_CMD_NONE) {
			c.cmd = fPendAssoc; c.seq = fAssoc.seq;
		} else if (fPendScan && !fScanTaken) {
			c.cmd = RTWL_CMD_SCAN; c.seq = fSeq; fScanTaken = true; fBssN = 0;
		}
		memcpy(a->structureOutput, &c, sizeof(c)); a->structureOutputSize = sizeof(c);
		return kIOReturnSuccess; }
	case RTWL_SEL_SCAN_RECORD: {
		const struct rtwl_bss_rec *b = (const struct rtwl_bss_rec *)a->structureInput;
		if (!b || a->structureInputSize < offsetof(struct rtwl_bss_rec, ie)) return kIOReturnBadArgument;
		scanRecord(b, a->structureInputSize - offsetof(struct rtwl_bss_rec, ie));
		return kIOReturnSuccess; }
	case RTWL_SEL_SCAN_DONE: {
		if (fPendScan) { fPendScan = false; fScanTaken = false; scanFinished(0); }
		return kIOReturnSuccess; }
	case RTWL_SEL_GET_ASSOC: {
		if (!a->structureOutput || a->structureOutputSize < sizeof(fAssoc)) return kIOReturnBadArgument;
		memcpy(a->structureOutput, &fAssoc, sizeof(fAssoc)); a->structureOutputSize = sizeof(fAssoc);
		/* The daemon stops the worker of an earlier join before it starts the next, and that worker
		 * reports "no link" on its way out. That report belongs to the old join, not the new one. */
		if (fPendAssoc == RTWL_CMD_ASSOC) { if (fChildAlive) fStaleDowns++; fChildAlive = true; rtww_step(RTWL_STEP_JOIN_TAKEN); }
		fPendAssoc = RTWL_CMD_NONE;
		return kIOReturnSuccess; }
	case RTWL_SEL_LINK: {
		const struct rtwl_link *l = (const struct rtwl_link *)a->structureInput;
		if (!l || a->structureInputSize < sizeof(*l)) return kIOReturnBadArgument;
		if (l->up) { rtww_step(RTWL_STEP_LINK_REPORTED); fStaleDowns = 0; linkUp(l); }
		else if (fStaleDowns) fStaleDowns--;
		else { fChildAlive = false; if (fPendAssoc != RTWL_CMD_ASSOC) linkDown("the daemon reports no link"); }
		return kIOReturnSuccess; }
	case RTWL_SEL_TX_POP:  return txPop(a);
	case RTWL_SEL_RX_PUSH: return rxPush(a);
	}
	return kIOReturnUnsupported;
}

/* The daemon takes one frame the system sent. No command gate (see externalMethod); the ring lock only. */
IOReturn RTW89Wifi::txPop(IOExternalMethodArguments *a)
{
	if (!a->structureOutput || a->structureOutputSize < RTWL_FRAME || !fTxBuf || !fRingLock) return kIOReturnBadArgument;
	uint16_t n = 0;
	IOSimpleLockLock(fRingLock);
	if (fTxN) {
		n = fTxLen[fTxHead];
		memcpy(a->structureOutput, fTxBuf + fTxHead * RTWL_FRAME, n);
		fTxHead = (fTxHead + 1) % RTWW_TXQ; fTxN--; fTxOut++;
	}
	IOSimpleLockUnlock(fRingLock);
	a->structureOutputSize = n;
	if (n) RTWW_STEP_FIRST(RTWL_STEP_TX_OUT, 16);
	return kIOReturnSuccess;
}

/* The daemon hands over one received frame. It is only queued here; it reaches the system from this driver's own
 * work-loop thread (rxDeliverEvent), never from the daemon's system call. */
IOReturn RTW89Wifi::rxPush(IOExternalMethodArguments *a)
{
	const uint8_t *f = (const uint8_t *)a->structureInput; const uint32_t n = a->structureInputSize;
	if (!f || n < 14 || n > RTWL_FRAME) return kIOReturnBadArgument;
	RTWW_STEP_FIRST(RTWL_STEP_RX_IN, 16);
	OSIncrementAtomic(&gRTWWRxSeen);
	if (gRTWWDebug & RTWL_DBG_RX_HOLD) { fRxDrop++; return kIOReturnSuccess; }
	/* no frame goes to a port the network stack has not attached yet: it has no BSD interface to carry it */
	if (fJoin != kJoinUp || !fEther || !fEther->getIfnet() || !fRxBuf || !fRingLock || !fRxSrc) { fRxDrop++; return kIOReturnNotReady; }
	bool kick = false, full = false;
	IOSimpleLockLock(fRingLock);
	if (fRxN >= RTWW_RXQ) full = true;
	else {
		const uint32_t slot = (fRxHead + fRxN) % RTWW_RXQ;
		memcpy(fRxBuf + slot * RTWL_FRAME, f, n); fRxLen[slot] = (uint16_t)n; fRxN++;
		if (!fRxCallPending) { fRxCallPending = true; kick = true; }
	}
	IOSimpleLockUnlock(fRingLock);
	if (full) { fRxDrop++; return kIOReturnNotReady; }
	if (kick) fRxSrc->interruptOccurred(NULL, NULL, 0);
	return kIOReturnSuccess;
}

/* Received frames reach the system from here, on this driver's own work loop, as mbufs through the classic port.
 * This thread is the ring's only consumer, so a slot stays put between reading its length and moving past it; the
 * mbuf is allocated outside the lock because the allocation may sleep. */
void RTW89Wifi::rxDeliverEvent(OSObject *owner, IOInterruptEventSource *, int)
{
	RTW89Wifi *me = (RTW89Wifi *)owner;
	if (!me || !me->fRingLock) return;
	rtww_step(RTWL_STEP_RX_DELIVER);
	for (;;) {
		IOSimpleLockLock(me->fRingLock);
		if (!me->fRxN) { me->fRxCallPending = false; IOSimpleLockUnlock(me->fRingLock); break; }
		const uint32_t slot = me->fRxHead; const uint16_t n = me->fRxLen[slot];
		IOSimpleLockUnlock(me->fRingLock);

		const bool live = me->fJoin == kJoinUp && me->fEther && me->fEther->getIfnet();
		mbuf_t m = live ? me->allocatePacket(n) : NULL;
		if (m && mbuf_copyback(m, 0, n, me->fRxBuf + slot * RTWL_FRAME, MBUF_DONTWAIT) != 0) { me->freePacket(m); m = NULL; }

		IOSimpleLockLock(me->fRingLock);
		me->fRxHead = (me->fRxHead + 1) % RTWW_RXQ; me->fRxN--;
		IOSimpleLockUnlock(me->fRingLock);

		if (m && me->fJoin == kJoinUp && me->fEther && me->fEther->getIfnet()) {
			me->fEther->inputPacket(m, n, 0, NULL);
			me->fRxIn++;
			RTWW_STEP_FIRST(RTWL_STEP_RX_ENQUEUED, 16);
		} else {
			if (m) me->freePacket(m);
			me->fRxDrop++;
		}
	}
}

#define RTWW_IMPL_RTW89Wifi
#include "io80211_stubs.inc"
