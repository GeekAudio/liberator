/*
 * RTW89WifiInterface.cpp
 * RTW89 for macOS
 *
 * The station interface RTW89Wifi presents to the Wi-Fi family of macOS 27: the object the system sees as the
 * Wi-Fi network port. It answers the family's requests, and it carries Ethernet frames between the system's
 * packet queues and the controller's frame queue for the daemon.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define RTWW_TU 2
#include "RTW89Wifi.h"

#define super IO80211InfraProtocol
OSDefineMetaClassAndStructors(RTW89WifiInterface, IO80211InfraProtocol)

#define RTWW_REGINFO_SIZE     0x130	/* the Ethernet registration record (IOSkywalkEthernetInterface) */
#define RTWW_NET_REGINFO_SIZE 0x108	/* its first part, the network registration record (IOSkywalkNetworkInterface) */
#define RTWW_NET_EXPANSION    0xc0	/* IOSkywalkNetworkInterface: its expansion record, whose first word is the record */

/* IOSkywalkEthernetInterface::copyRegistrationInfo keeps its own copy of the Ethernet record and publishes the
 * address at +0x108 as IOMACAddress. */
extern "C" IOReturn rtww_eth_copy_reginfo(void *iface, const void *info) asm("__ZN26IOSkywalkEthernetInterface20copyRegistrationInfoEPKNS_16RegistrationInfoE");
/* IONetworkInterface::setInterfaceSubType: 3 marks the BSD interface as Wi-Fi (IFNET_SUBFAMILY_WIFI). */
extern "C" bool rtww_set_subtype(void *iface, uint32_t subtype) asm("__ZN18IONetworkInterface19setInterfaceSubTypeEj");

bool RTW89WifiInterface::init(void)
{
	fCtl = NULL; fRegistered = false;
	/* The family's own plain init allocates the state its start reads; the dictionary form does not. */
	return rtww_infra_init(this);
}

void RTW89WifiInterface::free(void)
{
	super::free();
}

/* The Wi-Fi interface carries no frames. No packet pool and no packet queues are registered with Skywalk:
 * native drivers of this family that pass traffic register none, give the interface its registration records
 * directly, keep the network stack's own attach deferred for good, and move frames through a classic Ethernet
 * interface instead. The machine froze whenever the Skywalk queues were registered and live. */
bool RTW89WifiInterface::startWithController(RTW89Wifi *controller)
{
	fCtl = controller;

	/* The registration record: filled by the Skywalk family with its defaults, then the fields a
	 * station interface sets, and the radio's address. */
	uint8_t info[RTWW_REGINFO_SIZE]; bzero(info, sizeof(info));
	if (!rtww_init_reginfo(this, info, 1, sizeof(info))) return false;
	const uint32_t three = 3, one = 1, two = 2, zero = 0; const uint64_t rings = 0x8000000080ull;
	memcpy(info + 0x0c, &three, 4); memcpy(info + 0x10, &one, 4); memcpy(info + 0x14, &two, 4);
	memcpy(info + 0x24, &rings, 8); memcpy(info + 0x40, &zero, 4);
	memcpy(info + 0x108, controller->fMac, 6);
	RTWW_STEP("registration record filled");

	/* The network record is the Ethernet record's first 0x108 octets, with its own size. It is stored where
	 * registerNetworkInterface would have stored it (a data allocation whose address
	 * goes into the first word of the expansion record at +0xc0). */
	void **netSlot = *(void ***)((uint8_t *)this + RTWW_NET_EXPANSION);
	if (!netSlot) return false;
	if (!*netSlot) {
		uint8_t *n = (uint8_t *)IOMallocZeroData(RTWW_NET_REGINFO_SIZE);
		if (!n) return false;
		memcpy(n, info, RTWW_NET_REGINFO_SIZE);
		const uint32_t nsize = RTWW_NET_REGINFO_SIZE; memcpy(n + 4, &nsize, 4);
		*netSlot = n;
	}
	const IOReturn cr = rtww_eth_copy_reginfo(this, info);
	if (cr != kIOReturnSuccess) { IOLog("RTW89Wifi: registration record refused (0x%x)\n", cr); return false; }
	RTWW_STEP("registration records stored");

	/* The network stack's own attach stays deferred for good: the BSD interface is the classic port's
	 * (RTW89WifiEther), and it binds this interface to itself when the stack attaches it. */
	deferBSDAttach(true);
	RTWW_STEP("calling the family interface start");
	if (!rtww_infra_start(this, controller)) return false;
	fRegistered = true;
	RTWW_STEP("family interface start returned");
	setRunningState(false);
	return true;
}

IOReturn RTW89WifiInterface::enable(unsigned int options)
{ RTWW_TRACE("RTW89WifiInterface::enable");
	rtww_step(RTWL_STEP_IF_ENABLE);
	return super::enable(options);
}

IOReturn RTW89WifiInterface::disable(unsigned int options)
{ RTWW_TRACE("RTW89WifiInterface::disable");
	rtww_step(RTWL_STEP_IF_DISABLE);
	return super::disable(options);
}

/* ------------------------------------------------------------------------------------------------------------
 * The classic network port
 * ------------------------------------------------------------------------------------------------------------ */
#undef super
#define super IOEthernetInterface
OSDefineMetaClassAndStructors(RTW89WifiEther, IOEthernetInterface)

bool RTW89WifiEther::initWith(RTW89Wifi *controller, RTW89WifiInterface *wifi)
{
	fCtl = controller; fWifi = wifi; fBound = false;
	fBindWL = NULL; fBindSrc = NULL; fBindState = 0; fBindName[0] = 0;
	return super::init(controller);
}

/* The binding runs with the family's work-queue gate held, as every other call into the Wi-Fi interface does: the
 * family's own request path (reached from prepareBSDInterface) stops the machine with a panic unless the caller holds the controller queue's gate and is
 * not that queue's own thread, and it releases the gate while it waits (commandSleep) so the queue can serve the
 * request. */
IOReturn RTW89WifiEther::prepareGated(OSObject *, void *arg0, void *, void *, void *)
{
	/* runAction hands the action the gate's OWNER first (the controller, which built the gate) and our
	 * argument second. Reading the first as this port made fWifi a word out of the controller's memory and the
	 * "prepareBSDInterface" call land in the wrong method: a page fault, the freeze every attach of the
	 * network port caused. */
	RTW89WifiEther *me = (RTW89WifiEther *)arg0;
	if (!me || !me->fWifi) return kIOReturnNotReady;
	me->fBindState = 3;
	RTWW_STEP("port: inside the family gate, calling prepareBSDInterface");
	const IOReturn r = (IOReturn)me->fWifi->prepareBSDInterface(me->getIfnet(), 0);
	RTWW_STEP("port: prepareBSDInterface returned");
	return r;
}

/* Runs on the binding work loop: a thread of its own, holding none of the network stack's locks and none of the
 * family's. If the gate cannot be taken, only this thread waits; the step ring (read without the gate) says so. */
void RTW89WifiEther::bindEvent(OSObject *owner, IOInterruptEventSource *, int)
{
	RTW89WifiEther *me = (RTW89WifiEther *)owner;
	if (!me || !me->fCtl || !me->fCtl->fGate || !me->fWifi || me->fBindState != 1) return;
	me->fBindState = 2;
	IOWorkLoop *q = me->fCtl->fWorkQueue;
	/* What the queue looks like before the gate is asked for: if either answer is yes, this thread already holds
	 * the gate (inGate) or is the queue's own thread (onThread), and the family would refuse the request. */
	RTWW_STEP("port: bind thread running, asking for the family gate");
	if (q && q->inGate()) RTWW_STEP("port: bind thread already holds the family gate");
	if (q && q->onThread()) RTWW_STEP("port: bind thread is the family queue's thread");
	const IOReturn r = me->fCtl->fGate->runAction(prepareGated, me);
	me->fBindState = 4;
	RTWW_STEP("port: binding returned");
	if (r != kIOReturnSuccess) {
		IOLog("RTW89Wifi: binding the Wi-Fi interface to %s refused (0x%x)\n", me->fBindName, r);
		rtww_step(RTWL_STEP_PORT_REFUSED);
		return;
	}
	me->fBound = true;
	rtww_step(RTWL_STEP_PORT_BOUND);
	/* Only now does the Wi-Fi interface go public, so the system never sees a Wi-Fi port without a BSD interface. */
	me->fWifi->registerService();
	RTWW_STEP("port: Wi-Fi interface registered; bind done");
}

void RTW89WifiEther::dropBindLoop(void)
{
	if (fBindSrc) { if (fBindWL) fBindWL->removeEventSource(fBindSrc); fBindSrc->release(); fBindSrc = NULL; }
	if (fBindWL) { fBindWL->release(); fBindWL = NULL; }
}

void RTW89WifiEther::free(void)
{
	dropBindLoop();
	super::free();
}

/* The network stack calls this from its asynchronous attach thread. The Ethernet attach below allocates and attaches
 * the BSD interface; the binding of the Wi-Fi interface to it is then handed to a work loop of this driver and this
 * call returns, so the stack's thread is never the one waiting on the family's gate. Other drivers bind inside
 * this call; the family needs only the gate and a thread that is not its queue's, and
 * a thread of ours satisfies both. */
IOReturn RTW89WifiEther::attachToDataLinkLayer(IOOptionBits options, void *parameter)
{
	rtww_step(RTWL_STEP_PORT_ATTACH);
	RTWW_STEP("port: network stack attaching");
	if (!fWifi || !fCtl || !fCtl->fGate) return kIOReturnNotReady;
	if (!rtww_set_subtype(this, 3)) { RTWW_STEP("port: subtype refused"); return kIOReturnNotReady; }
	RTWW_STEP("port: subtype set, calling the Ethernet attach");
	IOReturn r = super::attachToDataLinkLayer(options, parameter);
	RTWW_STEP("port: Ethernet attach returned");
	if (r != kIOReturnSuccess) return r;

	/* The system finds the Wi-Fi port by the BSD name on the Wi-Fi interface. */
	snprintf(fBindName, sizeof(fBindName), "%s%u", ifnet_name(getIfnet()), ifnet_unit(getIfnet()));
	const char *name = fBindName;
	const uint8_t builtIn = 0;
	if (OSData *d = OSData::withBytes(&builtIn, sizeof(builtIn))) { fWifi->setProperty("built-in", d); d->release(); }
	if (OSString *s = OSString::withCString(name)) { fWifi->setProperty("IOInterfaceName", s); s->release(); }
	if (OSNumber *n = OSNumber::withNumber(ifnet_unit(getIfnet()), 32)) { fWifi->setProperty(kIOInterfaceUnit, n); n->release(); }
	if (OSString *s = OSString::withCString(ifnet_name(getIfnet()))) { fWifi->setProperty(kIOInterfaceNamePrefix, s); s->release(); }

	RTWW_STEP("port: building the binding work loop");
	dropBindLoop();
	fBindWL = IOWorkLoop::workLoop();
	fBindSrc = fBindWL ? IOInterruptEventSource::interruptEventSource(this, bindEvent) : NULL;
	if (!fBindSrc || fBindWL->addEventSource(fBindSrc) != kIOReturnSuccess) {
		IOLog("RTW89Wifi: no work loop for the binding of %s\n", name);
		rtww_step(RTWL_STEP_PORT_REFUSED);
		dropBindLoop();
		super::detachFromDataLinkLayer(options, parameter);
		return kIOReturnNoResources;
	}
	fBindState = 1;
	RTWW_STEP("port: handing the binding to its own thread");
	fBindSrc->interruptOccurred(NULL, NULL, 0);
	RTWW_STEP("port: attach returns; the binding finishes on its own thread");
	if (RTWW_STEP_MS) rtww_watchdog_stop();
	return kIOReturnSuccess;
}

void RTW89WifiEther::detachFromDataLinkLayer(IOOptionBits options, void *parameter)
{
	/* removeEventSource waits for a handler that is running, so a binding stuck in the gate would hold this call too:
	 * only drop the loop when the binding is not in flight. */
	if (fBindState != 2 && fBindState != 3) dropBindLoop();
	super::detachFromDataLinkLayer(options, parameter);
	fBound = false;
}

/* Once bound, the port names the Wi-Fi interface as its provider: the Skywalk family casts the provider of the
 * BSD interface it was bound to and expects its own interface class there. */
IOService *RTW89WifiEther::getProvider(void) const
{
	return fBound && fWifi ? (IOService *)fWifi : super::getProvider();
}
#undef super
#define super IO80211InfraProtocol

/* ------------------------------------------------------------------------------------------------------------
 * Requests. A request this driver does not serve is answered by the generated default in io80211_stubs.inc.
 * ------------------------------------------------------------------------------------------------------------ */
#define RTWW_HAVE_setMacAddress
#define RTWW_HAVE_getCHANNEL
#define RTWW_HAVE_getRSSI
#define RTWW_HAVE_getRATE
#define RTWW_HAVE_getOP_MODE
#define RTWW_HAVE_getTXPOWER
#define RTWW_HAVE_getPOWERSAVE
#define RTWW_HAVE_getSUPPORTED_CHANNELS
#define RTWW_HAVE_getHW_SUPPORTED_CHANNELS
#define RTWW_HAVE_getHW_ADDR
#define RTWW_HAVE_getWCL_CHANNELS_INFO
#define RTWW_HAVE_getWCL_BSS_INFO
#define RTWW_HAVE_setCIPHER_KEY
#define RTWW_HAVE_setWCL_SCAN_REQ
#define RTWW_HAVE_setWCL_SCAN_ABORT
#define RTWW_HAVE_setWCL_ASSOCIATE
#define RTWW_HAVE_setWCL_LEAVE_NETWORK
#define RTWW_HAVE_setWCL_JOIN_ABORT
#define RTWW_HAVE_setWCL_LINK_UP_DONE

/* The channels the radio is used on: 2.4 GHz 1-11 and 5 GHz 36-165, 20 MHz. Flags: 0x08 2.4 GHz, 0x10 5 GHz,
 * 0x02 20 MHz, 0x80 active scanning allowed, 0x100 radar detection required. */
static const struct { uint8_t ch; uint16_t flags; } kChannels[] = {
	{1, 0x8a}, {2, 0x8a}, {3, 0x8a}, {4, 0x8a}, {5, 0x8a}, {6, 0x8a}, {7, 0x8a}, {8, 0x8a}, {9, 0x8a}, {10, 0x8a}, {11, 0x8a},
	{36, 0x92}, {40, 0x92}, {44, 0x92}, {48, 0x92}, {52, 0x112}, {56, 0x112}, {60, 0x112}, {64, 0x112},
	{100, 0x112}, {104, 0x112}, {108, 0x112}, {112, 0x112}, {116, 0x112}, {120, 0x112}, {124, 0x112}, {128, 0x112},
	{132, 0x112}, {136, 0x112}, {140, 0x112}, {144, 0x112}, {149, 0x92}, {153, 0x92}, {157, 0x92}, {161, 0x92}, {165, 0x92},
};
#define RTWW_NCHANNELS (sizeof(kChannels) / sizeof(kChannels[0]))

struct rtww_channel { uint32_t version, channel, flags; };
struct rtww_channel_data { uint32_t version; struct rtww_channel channel; };
/* The macOS 27 record: version, count, up to 400 channels, then the caller's filter: a channel is listed when its
 * flags share a bit with `want` and none with `skip`; both zero means every channel. */
struct rtww_sup_channel_data { uint32_t version, count; struct rtww_channel channels[400]; uint32_t want, skip; };
static_assert(offsetof(struct rtww_sup_channel_data, want) == 0x12c8, "channel list filter");
struct rtww_rssi_data { uint32_t version, num_radios, unit; int32_t rssi[4]; int32_t aggregate; int32_t rssi_ext[4]; int32_t aggregate_ext; };
struct rtww_rate_data { uint32_t version, num_radios, rate[4]; };
struct rtww_opmode_data { uint32_t version, op_mode; };
struct rtww_txpower_data { uint32_t version, unit; int32_t txpower; };
struct rtww_powersave_data { uint32_t version, level; };
struct rtww_hw_addr { uint32_t version; uint8_t addr[6]; } __attribute__((packed));
/* The channel table of the newer path: 400 entries of 8 octets, then a count and the regulatory country. */
struct rtww_channel_info {
	struct { uint16_t chanspec; uint8_t power[4]; uint8_t channel; uint8_t flags; } __attribute__((packed)) entry[400];
	uint16_t count; char country[3]; uint8_t has6e;
} __attribute__((packed));
static_assert(sizeof(struct rtww_rssi_data) == 0x34, "rssi record");
static_assert(sizeof(struct rtww_channel_info) == 0xc86, "channel table");

uintptr_t RTW89WifiInterface::setMacAddress(mloAddrArray &addrs)
{ RTWW_TRACE("RTW89WifiInterface::setMacAddress");
	/* The system picks a per-network private address and this is where it is handed down. It is accepted - a
	 * refusal makes the system offer it again, sixteen times in half a minute, and never join - but the radio
	 * and the BSD interface both stay on the chip's own address. This chip receives data frames only for the
	 * address it was brought up with, and the port's address must be that same one (on Tahoe the
	 * interface on any other address joined and then received nothing). The port is set back to the chip's
	 * address at every link-up (RTW89Wifi::setPortLink), after anything the family's address agent applied. */
	(void)addrs;
	if (!fCtl) return (uint32_t)kIOReturnNotReady;
	rtww_step(RTWL_STEP_MAC_ASKED);
	return 0;
}

IOReturn RTW89WifiInterface::getCHANNEL(apple80211_channel_data *out)
{ RTWW_TRACE("RTW89WifiInterface::getCHANNEL");
	if (!out) return kIOReturnBadArgument;
	if (!fCtl || fCtl->fJoin != RTW89Wifi::kJoinUp) return kIOReturnNotReady;
	struct rtww_channel_data *d = (struct rtww_channel_data *)out;
	d->version = 1; d->channel.version = 1; d->channel.channel = fCtl->fLink.channel;
	d->channel.flags = fCtl->fLink.chflags ? fCtl->fLink.chflags : (fCtl->fLink.channel < 15 ? 0x8a : 0x92);
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::getRSSI(apple80211_rssi_data *out)
{ RTWW_TRACE("RTW89WifiInterface::getRSSI");
	if (!out) return kIOReturnBadArgument;
	if (!fCtl || fCtl->fJoin != RTW89Wifi::kJoinUp) return kIOReturnNotReady;
	struct rtww_rssi_data *d = (struct rtww_rssi_data *)out;
	bzero(d, sizeof(*d));
	d->version = 1; d->num_radios = 1;
	d->rssi[0] = d->aggregate = d->rssi_ext[0] = d->aggregate_ext = fCtl->fLink.rssi;
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::getRATE(apple80211_rate_data *out)
{ RTWW_TRACE("RTW89WifiInterface::getRATE");
	if (!out) return kIOReturnBadArgument;
	if (!fCtl || fCtl->fJoin != RTW89Wifi::kJoinUp) return kIOReturnNotReady;
	struct rtww_rate_data *d = (struct rtww_rate_data *)out;
	d->version = 1; d->num_radios = 1; d->rate[0] = fCtl->fLink.rate_mbps ? fCtl->fLink.rate_mbps : 144;
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::getOP_MODE(apple80211_opmode_data *out)
{ RTWW_TRACE("RTW89WifiInterface::getOP_MODE");
	if (!out) return kIOReturnBadArgument;
	struct rtww_opmode_data *d = (struct rtww_opmode_data *)out;
	d->version = 1; d->op_mode = 1;		/* station */
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::getTXPOWER(apple80211_txpower_data *out)
{ RTWW_TRACE("RTW89WifiInterface::getTXPOWER");
	if (!out) return kIOReturnBadArgument;
	struct rtww_txpower_data *d = (struct rtww_txpower_data *)out;
	d->version = 1; d->unit = 1; d->txpower = 100;	/* percent */
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::getPOWERSAVE(apple80211_powersave_data *out)
{ RTWW_TRACE("RTW89WifiInterface::getPOWERSAVE");
	if (!out) return kIOReturnBadArgument;
	struct rtww_powersave_data *d = (struct rtww_powersave_data *)out;
	d->version = 1; d->level = 0;
	return kIOReturnSuccess;
}

static IOReturn fill_channels(void *out)
{
	if (!out) return kIOReturnBadArgument;
	struct rtww_sup_channel_data *d = (struct rtww_sup_channel_data *)out;
	const uint32_t want = (d->want || d->skip) ? d->want : 0xffffffffu, skip = d->skip;
	uint32_t n = 0;
	for (unsigned i = 0; i < RTWW_NCHANNELS; i++) {
		if (!(kChannels[i].flags & want) || (kChannels[i].flags & skip)) continue;
		d->channels[n].version = 1; d->channels[n].channel = kChannels[i].ch; d->channels[n].flags = kChannels[i].flags; n++;
	}
	d->version = 1; d->count = n;
	return kIOReturnSuccess;
}
IOReturn RTW89WifiInterface::getSUPPORTED_CHANNELS(apple80211_sup_channel_data *out) { RTWW_TRACE("RTW89WifiInterface::getSUPPORTED_CHANNELS"); return fill_channels(out); }
IOReturn RTW89WifiInterface::getHW_SUPPORTED_CHANNELS(apple80211_sup_channel_data *out) { RTWW_TRACE("RTW89WifiInterface::getHW_SUPPORTED_CHANNELS"); return fill_channels(out); }

IOReturn RTW89WifiInterface::getHW_ADDR(apple80211_hw_mac_address *out)
{ RTWW_TRACE("RTW89WifiInterface::getHW_ADDR");
	if (!out || !fCtl) return kIOReturnBadArgument;
	struct rtww_hw_addr *d = (struct rtww_hw_addr *)out;
	d->version = 1; memcpy(d->addr, fCtl->fMac, 6);
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::getWCL_CHANNELS_INFO(apple80211ChannelInfo *out)
{ RTWW_TRACE("RTW89WifiInterface::getWCL_CHANNELS_INFO");
	if (!out) return kIOReturnBadArgument;
	struct rtww_channel_info *d = (struct rtww_channel_info *)out;
	bzero(d, sizeof(*d));
	for (unsigned i = 0; i < RTWW_NCHANNELS; i++) {
		d->entry[i].chanspec = rtww_chanspec_20mhz(kChannels[i].ch, 0);
		d->entry[i].channel = kChannels[i].ch;
		d->entry[i].flags = (kChannels[i].flags & 0x100) ? 0x02 : 0;	/* radar detection */
	}
	d->count = RTWW_NCHANNELS; d->country[0] = 'U'; d->country[1] = 'S';
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::getWCL_BSS_INFO(apple80211_beacon_msg *out)
{ RTWW_TRACE("RTW89WifiInterface::getWCL_BSS_INFO");
	if (!out || !fCtl) return kIOReturnBadArgument;
	rtww_step(RTWL_STEP_BSS_ASKED);
	return fCtl->currentBss((struct rtww_beacon_msg *)out);
}

/* The family asks for this record straight after a join. Answering it with a
 * success is what stopped the machine dead four times: the step ring ends on this request every time, with the
 * heartbeat stopping with it, so the kernel went down inside the family's own read of the record rather than
 * anywhere in this driver.
 *
 * The reason is that the record is not ours to leave alone. The layout is:
 *
 *     +0x000  the rate set            +0x0cc  the very high throughput set
 *     +0x0bc  the modulation set      +0x0d4  the high efficiency set
 *     +0x0dc  the extremely high throughput set
 *     +0x0e4  the multi-link context  +0x120  the robust network IE, 0x101 octets
 *
 * so the record runs to 0x221 octets. A native driver fills the rate sets and the IE on every call, and
 * fills the multi-link context only when the radio has one - it returns success without touching that field
 * otherwise, which is why the field is not what matters here. What matters is that a caller which is handed a
 * success reads all of the rest, and this driver had written none of it.
 *
 * The family allocates the record itself, zeroed and 0x224 octets long, copies the rate sets and the IE into
 * its own state, hands +0xe4 to its multi-link handling and then brings the link up. So an untouched record is
 * an all-zero one, and the field a native driver never leaves zero is the rate set. That is the one filled here, from the
 * radio's own basic rates for the band of the link, together with the modulation maps for one spatial stream.
 * The multi-link context stays zero, as a native driver leaves it on a radio without one, and the
 * IE length (+0x11c) stays zero.
 *
 * Refusing the request is safe but costs the link every time: the family leaves with "Update Bss fail"
 * straight after a clean association. */
struct rtww_rate { uint32_t version, rate, flags; };
struct rtww_ext_bss {
	uint32_t version; uint16_t num_rates; uint16_t pad0;
	struct rtww_rate rates[15];				/* +0x008 */
	uint32_t ht_version;  uint8_t ht_map[10]; uint8_t pad1[2];	/* +0x0bc */
	uint32_t vht_version; uint16_t vht_map; uint16_t pad2;		/* +0x0cc */
	uint32_t he_version;  uint16_t he_map;  uint16_t pad3;		/* +0x0d4 */
	uint32_t be_version;  uint16_t be_map;  uint16_t pad4;		/* +0x0dc */
	uint8_t  mlo[0x38];						/* +0x0e4 */
	uint32_t ie_len;						/* +0x11c */
	uint8_t  ie[0x101];						/* +0x120 */
	uint8_t  pad5[3];
};
static_assert(offsetof(struct rtww_ext_bss, ht_version) == 0xbc, "rate set size");
static_assert(offsetof(struct rtww_ext_bss, vht_version) == 0xcc, "ht set");
static_assert(offsetof(struct rtww_ext_bss, he_version) == 0xd4, "vht set");
static_assert(offsetof(struct rtww_ext_bss, be_version) == 0xdc, "he set");
static_assert(offsetof(struct rtww_ext_bss, mlo) == 0xe4, "mlo context");
static_assert(offsetof(struct rtww_ext_bss, ie_len) == 0x11c, "ie length");
static_assert(offsetof(struct rtww_ext_bss, ie) == 0x120, "ie");
static_assert(sizeof(struct rtww_ext_bss) == 0x224, "record size");

#define RTWW_HAVE_getWCL_EXTENDED_BSS_INFO
IOReturn RTW89WifiInterface::getWCL_EXTENDED_BSS_INFO(apple80211_extended_bss_info *out)
{ RTWW_TRACE("RTW89WifiInterface::getWCL_EXTENDED_BSS_INFO");
	if (!out || !fCtl) return kIOReturnBadArgument;
	rtww_step(RTWL_STEP_EXT_BSS_ASKED);
	if (fCtl->fJoin != RTW89Wifi::kJoinUp) return kIOReturnNotReady;
	struct rtww_ext_bss *r = (struct rtww_ext_bss *)out;
	bzero(r, sizeof(*r));
	/* Basic rates in megabits per second; 5.5 has no whole-number form
	 * and is left out of the 2.4 GHz set. */
	static const uint32_t k24[] = { 1, 2, 11, 6, 9, 12, 18, 24, 36, 48, 54 };
	static const uint32_t k5[]  = { 6, 9, 12, 18, 24, 36, 48, 54 };
	const bool is24 = fCtl->fLink.channel != 0 && fCtl->fLink.channel < 15;
	const uint32_t *rates = is24 ? k24 : k5;
	const uint16_t n = is24 ? (uint16_t)(sizeof(k24) / sizeof(k24[0])) : (uint16_t)(sizeof(k5) / sizeof(k5[0]));
	r->version = 1; r->num_rates = n;
	for (uint16_t i = 0; i < n; i++) { r->rates[i].version = 1; r->rates[i].rate = rates[i]; }
	/* One spatial stream: HT MCS 0-7; VHT and HE MCS 0-9 for stream one and "not supported" for the rest
	 * (two bits per stream, 3 = none); nothing for EHT. */
	r->ht_version = 1;  r->ht_map[0] = 0xff;
	r->vht_version = 1; r->vht_map = 0xfffe;
	r->he_version = 1;  r->he_map = 0xfffe;
	r->be_version = 1;  r->be_map = 0xffff;
	/* The robust-network element of the network joined, whole (id, length, body), at +0x120, as a native driver
	 * writes it on every call. The family copies these 0x101 octets into its own state for the link it is bringing
	 * up. Left zero, the family was handed an empty element for a
	 * protected network, and every saved join hang ended on this request. The element comes from the scan record of
	 * the network joined; a WPA vendor element (00:50:f2 type 1) stands in only when there is no RSN element.
	 * +0x11c stays zero. */
	for (unsigned i = 0; i < fCtl->fBssN; i++) {
		const struct rtww_beacon_msg *m = &fCtl->fBss[i];
		if (memcmp(m->meta.bssid, fCtl->fLink.bssid, 6)) continue;
		const uint32_t il = m->meta.ie_len < sizeof(m->ie) ? m->meta.ie_len : (uint32_t)sizeof(m->ie);
		const uint8_t *rsn = NULL, *wpa = NULL;
		for (uint32_t p = 0; p + 2 <= il && p + 2 + m->ie[p + 1] <= il; p += 2 + m->ie[p + 1]) {
			const uint8_t *e = m->ie + p;
			if (e[0] == 48 && !rsn) rsn = e;
			if (e[0] == 221 && e[1] >= 4 && e[2] == 0x00 && e[3] == 0x50 && e[4] == 0xf2 && e[5] == 1 && !wpa) wpa = e;
		}
		const uint8_t *e = rsn ? rsn : wpa;
		if (e) { const uint32_t elen = 2u + e[1]; memcpy(r->ie, e, elen <= sizeof(r->ie) ? elen : sizeof(r->ie)); }
		break;
	}
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::setCIPHER_KEY(apple80211_key *key)
{ RTWW_TRACE("RTW89WifiInterface::setCIPHER_KEY");
	/* The key exchange runs in the daemon. A pairwise master key or passphrase handed down here is kept for
	 * the next join; session keys the system might offer are not installed by this path. */
	if (!key || !fCtl) return kIOReturnBadArgument;
	uint32_t kind; memcpy(&kind, (const uint8_t *)key + RTWW_KEY_KIND, 4);
	if (kind >= 6 && kind <= 8) fCtl->storeKey((const uint8_t *)key);
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::setWCL_SCAN_REQ(apple80211ScanRequest *req)
{ RTWW_TRACE("RTW89WifiInterface::setWCL_SCAN_REQ");
	/* The daemon scans every channel it has; the request is the trigger. Results and the end of the scan are
	 * reported as events, never from inside this call. */
	if (!req || !fCtl) return kIOReturnBadArgument;
	return fCtl->requestScan();
}

IOReturn RTW89WifiInterface::setWCL_SCAN_ABORT(void *)
{ RTWW_TRACE("RTW89WifiInterface::setWCL_SCAN_ABORT");
	if (fCtl) fCtl->abortScan();
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::setWCL_ASSOCIATE(apple80211AssocCandidates *req)
{ RTWW_TRACE("RTW89WifiInterface::setWCL_ASSOCIATE");
	if (!req || !fCtl) return kIOReturnBadArgument;
	rtww_step(RTWL_STEP_JOIN_ASKED);
	return fCtl->requestJoin((const uint8_t *)req);
}

IOReturn RTW89WifiInterface::setWCL_LEAVE_NETWORK(apple80211_leave_network *)
{ RTWW_TRACE("RTW89WifiInterface::setWCL_LEAVE_NETWORK");
	if (fCtl) fCtl->requestLeave();
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::setWCL_JOIN_ABORT(apple80211_wcl_abort_join *)
{ RTWW_TRACE("RTW89WifiInterface::setWCL_JOIN_ABORT");
	if (!fCtl) return kIOReturnSuccess;
	fCtl->fJoin = RTW89Wifi::kJoinIdle;	/* an aborted join is not reported as a failed one */
	fCtl->requestLeave();
	fCtl->post(RTWW_M_WCL_JOIN_ABORT_DONE, NULL, 0);
	return kIOReturnSuccess;
}

IOReturn RTW89WifiInterface::setWCL_LINK_UP_DONE(void *) { RTWW_TRACE("RTW89WifiInterface::setWCL_LINK_UP_DONE"); return kIOReturnSuccess; }

#define RTWW_IMPL_RTW89WifiInterface
#include "io80211_stubs.inc"
