/*
 * io80211_iface_slots.inc
 * RTW89 for macOS
 *
 * Virtual method table layout of IO80211Interface in IO80211FamilyLegacy.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

	virtual void free();
	virtual IOReturn configureReport(IOReportChannelList *l, IOReportConfigureAction a, void *r, void *d);
	virtual IOReturn updateReport(IOReportChannelList *l, IOReportUpdateAction a, void *r, void *d);
	virtual bool terminate(IOOptionBits o);
	virtual bool attach(IOService *p);
	virtual void detach(IOService *p);
	virtual IOReturn newUserClient(task *o, void *s, UInt32 t, OSDictionary *p, IOUserClient **h);
	virtual const char * stringFromReturn(IOReturn rc);
	virtual int errnoFromReturn(IOReturn rc);
	virtual bool init(IONetworkController *c);
	virtual UInt32 inputPacket(mbuf_t m, UInt32 len, IOOptionBits o, void *p);
	virtual bool inputEvent(UInt32 type, void *data);
	virtual IOReturn performCommand(IONetworkController *c, unsigned long cmd, void *a0, void *a1);
	virtual IOReturn attachToDataLinkLayer(IOOptionBits o, void *p);
	virtual void detachFromDataLinkLayer(IOOptionBits o, void *p);
	virtual void * setPoweredOnByUser(bool a0);
	virtual void * setEnabledBySystem(bool a0);
	virtual void * setLinkState(IO80211LinkState a0, unsigned int a1);
	virtual void * setLinkState(IO80211LinkState a0, int a1, unsigned int a2);
	virtual void * outputPacket(__mbuf* a0, void* a1);
	virtual void * setLinkQualityMetric(int a0);
	virtual void * handleDebugCmd(apple80211_debug_command* a0);
	virtual void * _RESERVEDIO80211Interface0(void);
	virtual void * _RESERVEDIO80211Interface1(void);
	virtual void * _RESERVEDIO80211Interface2(void);
	virtual void * _RESERVEDIO80211Interface3(void);
	virtual void * _RESERVEDIO80211Interface4(void);
	virtual void * _RESERVEDIO80211Interface5(void);
	virtual void * _RESERVEDIO80211Interface6(void);
	virtual void * _RESERVEDIO80211Interface7(void);
	virtual void * _RESERVEDIO80211Interface8(void);
	virtual void * _RESERVEDIO80211Interface9(void);
	virtual void * _RESERVEDIO80211Interface10(void);
	virtual void * _RESERVEDIO80211Interface11(void);
	virtual void * _RESERVEDIO80211Interface12(void);
	virtual void * _RESERVEDIO80211Interface13(void);
	virtual void * _RESERVEDIO80211Interface14(void);
	virtual void * _RESERVEDIO80211Interface15(void);
