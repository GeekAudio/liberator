/*
 * io80211_vif_slots.inc
 * RTW89 for macOS
 *
 * Virtual method table layout of IO80211VirtualInterface in IO80211FamilyLegacy.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

	virtual void free();
	virtual bool willTerminate(IOService *p, IOOptionBits o);
	virtual IOReturn configureReport(IOReportChannelList *l, IOReportConfigureAction a, void *r, void *d);
	virtual IOReturn updateReport(IOReportChannelList *l, IOReportUpdateAction a, void *r, void *d);
	virtual bool terminate(IOOptionBits o);
	virtual bool attach(IOService *p);
	virtual void detach(IOService *p);
	virtual IOReturn newUserClient(task *o, void *s, UInt32 t, OSDictionary *p, IOUserClient **h);
	virtual const char * stringFromReturn(IOReturn rc);
	virtual int errnoFromReturn(IOReturn rc);
	virtual IOReturn powerStateWillChangeTo(IOPMPowerFlags f, unsigned long s, IOService *w);
	virtual IOReturn powerStateDidChangeTo(IOPMPowerFlags f, unsigned long s, IOService *w);
	virtual bool init(IO80211Controller* a0, ether_addr* a1, unsigned int a2, char const* a3);
	virtual void * createPeerManager(ether_addr* a0, IO80211PeerManager** a1);
	virtual void * getMediumType(void);
	virtual void * setLinkState(IO80211LinkState a0, unsigned int a1);
	virtual void * dequeueOutputPacketsWithServiceClass(unsigned int a0, IOMbufServiceClass a1, __mbuf** a2, __mbuf** a3, unsigned int* a4, unsigned long long* a5);
	virtual void * outputPacket(__mbuf* a0, void* a1);
	virtual void * setEnabledBySystem(bool a0);
	virtual void * handleIoctl(unsigned long a0, void* a1);
	virtual void * inputPacket(__mbuf* a0, packet_info_tag* a1);
	virtual void * controllerWillChangePowerState(IO80211Controller* a0, unsigned long a1, unsigned int a2, IOService* a3);
	virtual void * controllerDidChangePowerState(IO80211Controller* a0, unsigned long a1, unsigned int a2, IOService* a3);
	virtual void * handleDebugCmd(apple80211_debug_command* a0);
	virtual void * signalOutputThread(void);
	virtual void * isOutputFlowControlled(void);
	virtual void * setOutputFlowControlled(void);
	virtual void * clearOutputFlowControlled(void);
	virtual void * outputStart(unsigned int a0);
	virtual void * configureAQMOutput(void);
	virtual void * setUnitNumber(char const* a0);
	virtual void * initIfnetEparams(ifnet_init_eparams* a0);
	virtual void * attachToBpf(void);
	virtual void * configureIfnet(void);
	virtual void * _RESERVEDIO80211VirtualInterface0(void);
	virtual void * _RESERVEDIO80211VirtualInterface1(void);
	virtual void * _RESERVEDIO80211VirtualInterface2(void);
	virtual void * _RESERVEDIO80211VirtualInterface3(void);
	virtual void * _RESERVEDIO80211VirtualInterface4(void);
	virtual void * _RESERVEDIO80211VirtualInterface5(void);
	virtual void * _RESERVEDIO80211VirtualInterface6(void);
	virtual void * _RESERVEDIO80211VirtualInterface7(void);
	virtual void * _RESERVEDIO80211VirtualInterface8(void);
	virtual void * _RESERVEDIO80211VirtualInterface9(void);
	virtual void * _RESERVEDIO80211VirtualInterface10(void);
	virtual void * _RESERVEDIO80211VirtualInterface11(void);
	virtual void * _RESERVEDIO80211VirtualInterface12(void);
	virtual void * _RESERVEDIO80211VirtualInterface13(void);
	virtual void * _RESERVEDIO80211VirtualInterface14(void);
	virtual void * _RESERVEDIO80211VirtualInterface15(void);
