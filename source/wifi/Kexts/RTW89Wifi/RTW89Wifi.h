/*
 * RTW89Wifi.h
 * RTW89 for macOS
 *
 * The two classes RTW89Wifi.kext presents to the Wi-Fi family of macOS 27.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW89WIFI_H
#define RTW89WIFI_H

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOInterruptEventSource.h>
#include <libkern/OSAtomic.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <IOKit/IOLocks.h>
#include <IOKit/network/IOEthernetInterface.h>
#include <IOKit/network/IONetworkMedium.h>
#include <IOKit/network/IOOutputQueue.h>
#include <sys/kpi_mbuf.h>
#include <net/kpi_interface.h>
#include "io80211_family.h"

typedef unsigned int (*rtww_txsub_action)(OSObject *owner, OSObject *queue, void *const *packets, unsigned int count, void *refCon);
typedef unsigned int (*rtww_comp_action)(OSObject *owner, OSObject *queue, void **packets, unsigned int count, void *refCon);
#include "io80211_bindings.h"
#include "io80211_wcl.h"
#include "rtw89wifi_abi.h"
#include "../RTW89Bridge/rtwb_metadata.h"
#include "rtww_kept_key.h"

/* The class declarations in io80211_family.h continue the SDK's own IOService and IOEthernetController, so the
 * SDK must be the one they were generated against (macOS 27). An older SDK has smaller base classes and every
 * slot after them would be off. */
static_assert(sizeof(IOService) == 0x88, "build with the macOS 27 SDK");
static_assert(sizeof(IOEthernetController) == 0x118, "build with the macOS 27 SDK");
static_assert(sizeof(IO80211Controller) == 0x128 && sizeof(IO80211InfraProtocol) == 0x130, "family class sizes");

#define RTWW_VERSION "1.0.0"

/* A diagnostic build (RTWW_STEP_MS > 0) logs every start step and pauses after it, so the last step reached is in
 * the log even when the machine stops right after it. Release builds leave it at 0: one log line, no pause. */
#ifndef RTWW_STEP_MS
#define RTWW_STEP_MS 0
#endif
/* In the diagnostic build each step also re-arms a watchdog: if the next step does not come within 15 s, the
 * kernel is panicked on purpose, naming the last step, so the panic report holds every thread's stack. */
void rtww_watchdog_step(const char *what);
void rtww_watchdog_stop(void);
/* Every start step also marks the step ring (0x30000 | source file << 12 | line), so a reader that is attached
 * before a risky step records it on disk even if the machine then stops. */
#define RTWW_STEP(what) do { rtww_step(0x30000u | ((uint32_t)RTWW_TU << 12) | (uint32_t)__LINE__); IOLog("RTW89Wifi step: %s\n", (what)); if (RTWW_STEP_MS) { rtww_watchdog_step(what); IOSleep(RTWW_STEP_MS); } } while (0)
/* In the diagnostic build every method the system can call logs its name on entry, whether interrupts were enabled
 * (the interrupt flag of RFLAGS, read directly), and busy-waits so the line leaves the machine before anything after
 * it can stop the machine. A busy wait, not a sleep: some callers may hold a spin lock. Release builds: nothing. */
static inline unsigned rtww_if_on(void) { unsigned long f; __asm__ volatile ("pushfq; popq %0" : "=r"(f)); return (unsigned)((f >> 9) & 1); }
/* Each call site logs its first 20 calls and pauses on the first 4 only: a few methods (the work loop, the logger)
 * are asked for constantly and a pause on every call would stall the start. */
#define RTWW_TRACE_HOT(fn) do { if (RTWW_STEP_MS) { static volatile SInt32 rtww_n; const SInt32 rtww_k = OSIncrementAtomic(&rtww_n); \
	if (rtww_k < 20) { IOLog("RTW89Wifi call: %s #%d if=%u\n", (fn), (int)rtww_k, rtww_if_on()); if (rtww_k < 4) IODelay(250000); } } } while (0)
/* Every method the system can call also marks a step, in every build: 0x20000 | source file << 12 | line. A stop
 * that comes inside the family, after the driver has returned, then still shows the last call the family made into
 * this driver - which is what a step at the structural points alone could not show. The handful of methods the
 * family asks for constantly (work loop, logger) use RTWW_TRACE_HOT and mark nothing, so they cannot push the
 * interesting calls out of the ring. */
#ifndef RTWW_TU
#define RTWW_TU 0
#endif
void rtww_step(uint32_t step);
#define RTWW_TRACE(fn) do { rtww_step(0x20000u | ((uint32_t)RTWW_TU << 12) | (uint32_t)__LINE__); RTWW_TRACE_HOT(fn); } while (0)
#define RTWW_TXQ     256	/* frames waiting for the daemon */
#define RTWW_BSS_MAX 64		/* networks kept from the last scan */
#define RTWW_RXQ     128	/* received frames waiting to be handed to the system */

/* The step marks. A join and the data path mark each step they reach in a plain ring in the driver's own memory.
 * A reader takes the ring through the user client without the command gate, so a gate that stops opening cannot
 * keep the last step from reaching a file. There is no lock: one atomic increment picks the slot, the record is
 * filled, and its sequence number is written last, so a reader never sees half a record. This exists because a
 * join can stop the machine completely enough that the kernel log is lost with it. */
void rtww_step(uint32_t step);
/* The per-packet steps. They used to be marked for the first few packets of each kind only, which hid the data
 * path completely once those were spent: a stop that came after link-up then looked as if it had happened at the
 * last structural step. Every packet is marked now; the reader reports any steps the ring dropped between two
 * reads, so a busy link costs detail, never the position of the last step. `n` is kept for the call sites. */
#define RTWW_STEP_FIRST(step, n) do { (void)(n); rtww_step(step); } while (0)

/* One log line per request the first time it arrives, so a trial shows what the system asks for. */
#define RTWW_SEEN_SLOTS 1024
extern volatile UInt8 gRTWWSeen[RTWW_SEEN_SLOTS];
/* Every such request also marks a step, 0x10000 | slot, every time it arrives. */
#define RTWW_REQ(name, slot, what)                                                                  \
	do {                                                                                        \
		rtww_step(0x10000u | (uint32_t)(slot));                                             \
		if ((slot) < RTWW_SEEN_SLOTS && !OSTestAndSet(0, &gRTWWSeen[(slot)]))               \
			IOLog("RTW89Wifi: request %s (slot %d): %s\n", (name), (int)(slot), (what)); \
	} while (0)

class RTW89Wifi;

class RTW89WifiInterface : public IO80211InfraProtocol {
	OSDeclareDefaultStructors(RTW89WifiInterface)
	friend class RTW89Wifi;
public:
	bool init(void) APPLE_KEXT_OVERRIDE;
	void free(void) APPLE_KEXT_OVERRIDE;
	IOReturn enable(unsigned int options) APPLE_KEXT_OVERRIDE;
	IOReturn disable(unsigned int options) APPLE_KEXT_OVERRIDE;

	bool startWithController(RTW89Wifi *controller);

#define RTWW_DECL_RTW89WifiInterface
#include "io80211_stubs.inc"
#undef RTWW_DECL_RTW89WifiInterface

private:
	RTW89Wifi *fCtl;
	bool       fRegistered;	/* the family's interface start has returned; events may be posted */
};

/* The network port the system sends and receives through. The Wi-Fi interface above carries the family's requests
 * and events only; Ethernet frames travel through this classic interface, as mbufs, the way RTW89Legacy carries them
 * on Tahoe. When the network stack attaches it, the Wi-Fi interface is bound to its BSD interface
 * (prepareBSDInterface), so the system sees one Wi-Fi port. */
class RTW89WifiEther : public IOEthernetInterface {
	OSDeclareDefaultStructors(RTW89WifiEther)
public:
	bool initWith(RTW89Wifi *controller, RTW89WifiInterface *wifi);
	IOReturn attachToDataLinkLayer(IOOptionBits options, void *parameter) APPLE_KEXT_OVERRIDE;
	void detachFromDataLinkLayer(IOOptionBits options, void *parameter) APPLE_KEXT_OVERRIDE;
	IOService *getProvider(void) const APPLE_KEXT_OVERRIDE;
	void free(void) APPLE_KEXT_OVERRIDE;
private:
	static IOReturn prepareGated(OSObject *o, void *, void *, void *, void *);
	/* The binding runs on its own work loop, after the network stack's attach has returned (see attachToDataLinkLayer). */
	static void bindEvent(OSObject *owner, IOInterruptEventSource *src, int count);
	void dropBindLoop(void);
	RTW89Wifi *fCtl;
	RTW89WifiInterface *fWifi;
	bool fBound;
	IOWorkLoop *fBindWL;
	IOInterruptEventSource *fBindSrc;
	volatile int fBindState;	/* 0 idle, 1 queued, 2 running, 3 inside the gate, 4 finished */
	char fBindName[16];
};

class RTW89Wifi : public IO80211Controller {
	OSDeclareDefaultStructors(RTW89Wifi)
	friend class RTW89WifiInterface;
	friend class RTW89WifiClient;
	friend class RTW89WifiEther;
public:
	/* the classic network port (RTW89WifiEther) */
	IONetworkInterface *createInterface(void) APPLE_KEXT_OVERRIDE;
	UInt32   outputPacket(mbuf_t m, void *param) APPLE_KEXT_OVERRIDE;
	IOReturn enable(IONetworkInterface *i) APPLE_KEXT_OVERRIDE;
	IOReturn disable(IONetworkInterface *i) APPLE_KEXT_OVERRIDE;
	IOReturn setPromiscuousMode(bool on) APPLE_KEXT_OVERRIDE;
	IOReturn setMulticastMode(bool on) APPLE_KEXT_OVERRIDE;
	IOReturn setMulticastList(IOEthernetAddress *a, UInt32 n) APPLE_KEXT_OVERRIDE;

	bool init(OSDictionary *d) APPLE_KEXT_OVERRIDE;
	void free(void) APPLE_KEXT_OVERRIDE;
	bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
	IOWorkLoop *getWorkLoop(void) const APPLE_KEXT_OVERRIDE;
	IOReturn getHardwareAddress(IOEthernetAddress *a) APPLE_KEXT_OVERRIDE;
	IOReturn newUserClient(task_t t, void *sid, UInt32 type, OSDictionary *p, IOUserClient **h) APPLE_KEXT_OVERRIDE;
	uintptr_t createWorkQueue(void) APPLE_KEXT_OVERRIDE;
	uintptr_t getWorkQueue(void) const APPLE_KEXT_OVERRIDE;
	uintptr_t getLogPipes(CCPipe **a, CCPipe **b, CCPipe **c) APPLE_KEXT_OVERRIDE;

#define RTWW_DECL_RTW89Wifi
#include "io80211_stubs.inc"
#undef RTWW_DECL_RTW89Wifi

private:
	enum { kJoinIdle = 0, kJoinPending, kJoinUp };

	/* called by the interface, always on the work queue */
	IOReturn requestScan(void);
	void     abortScan(void);
	void     scanFinished(uint32_t status);
	IOReturn requestJoin(const uint8_t *request);
	void     requestLeave(void);
	void     storeKey(const uint8_t *key);
	IOReturn currentBss(struct rtww_beacon_msg *out);
	static void rxDeliverEvent(OSObject *owner, IOInterruptEventSource *src, int count);
	IOReturn txPop(IOExternalMethodArguments *a);
	IOReturn rxPush(IOExternalMethodArguments *a);
	void     publishEther(void);
	void     setPortLink(bool up);

	static IOReturn ucGated(OSObject *o, void *sel, void *a, void *, void *);
	static IOReturn ucSteps(IOExternalMethodArguments *a);
	IOReturn uc(uint32_t sel, IOExternalMethodArguments *a);
	void scanRecord(const struct rtwl_bss_rec *b, size_t ieHave);
	void linkUp(const struct rtwl_link *l);
	void linkDown(const char *why);
	void post(unsigned msg, void *data, unsigned long len);
	void postAvailable(bool on);
	void postLink(bool up, const uint8_t bssid[6]);
	void postConnect(uint16_t status, uint16_t detail, const uint8_t bssid[6]);

	void     state(const char *s);
	unsigned stage(void);
	bool     buildLogging(void);
	void     releaseLogging(void);
	void     dropGate(void);
	void     publishInterface(void);

	IOService *fBridge;
	IOWorkLoop *fProviderWL, *fOwnWL, *fWorkQueue;
	bool fFamilyUp;	/* the family's start has returned: getWorkLoop answers the family's work queue */
	IOCommandGate *fGate;
	RTW89WifiInterface *fIface;
	OSObject *fLogPipe, *fLogStream, *fDataPipe, *fDataStream, *fCCReporter, *fFaultReporter;
	bool     fHaveMac, fStarted, fPowerOn;
	uint8_t  fMac[6];
	uint8_t  fStaMac[6];	/* the address the system asked the station to use; all zero = the chip's own */

	bool     fPendScan, fScanTaken;
	bool     fChildAlive;	/* the daemon has a join worker running */
	unsigned fStaleDowns;	/* "no link" reports still owed by workers that were replaced */
	uint32_t fPendAssoc, fSeq;
	int      fJoin;
	uint8_t  fJoinBssid[6];
	uint64_t fLqmLast; uint32_t fLqmRxBase;	/* the last link-quality report to the family, and the frame count then */
	void postLqm(void);
	struct rtwl_assoc fAssoc;
	struct rtwl_link  fLink;
	uint8_t  fStoredKey[RTWW_KEY_OCTETS + RTWW_KEY_MAX];
	/* The network the kept key belongs to. A key handed down has no network name with it, so it belongs to the first
	 * network joined after it arrived and to that one only: it is never offered to another network. */
	struct rtww_kept_key fKept;
	void     forgetKey(void);

	RTW89WifiEther *fEther;
	bool fLogPipeStarted, fDataPipeStarted;	/* CCPipe::startPipe answered (see rtww_start_pipe) */
	bool fEtherRegistered;	/* the port has gone to the network stack (held back until RTWL_DBG_PORT_GO) */
	IONetworkMedium *fMedium;
	/* Guards both frame rings. The daemon's frame calls run without the command gate (they come ~1000 times a
	 * second and the gate is the family's global work queue), the system's transmit comes from any network thread,
	 * and delivery runs on this driver's own work loop; only ring bookkeeping and copies happen under it. */
	IOSimpleLock *fRingLock;
	uint8_t *fRxBuf; uint16_t fRxLen[RTWW_RXQ]; uint32_t fRxHead, fRxN; bool fRxCallPending; IOInterruptEventSource *fRxSrc;
	uint8_t *fTxBuf; uint16_t fTxLen[RTWW_TXQ]; uint32_t fTxHead, fTxN, fTxDrop, fTxOut, fRxIn, fRxDrop;
	struct rtww_beacon_msg *fBss; unsigned fBssN;
};

#endif
