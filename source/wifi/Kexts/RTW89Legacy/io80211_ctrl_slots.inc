/*
 * io80211_ctrl_slots.inc
 * RTW89 for macOS
 *
 * Virtual method table layout of IO80211Controller in IO80211FamilyLegacy.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

	virtual void free();
	virtual bool init(OSDictionary *d);
	virtual IOReturn configureReport(IOReportChannelList *l, IOReportConfigureAction a, void *r, void *d);
	virtual IOReturn updateReport(IOReportChannelList *l, IOReportUpdateAction a, void *r, void *d);
	virtual bool start(IOService *p);
	virtual void stop(IOService *p);
	virtual IOService * getProvider() const;
	virtual IOWorkLoop * getWorkLoop() const;
	virtual const char * stringFromReturn(IOReturn rc);
	virtual int errnoFromReturn(IOReturn rc);
	virtual IOOutputQueue * getOutputQueue() const;
	virtual bool createWorkLoop();
	virtual IOReturn enable(IONetworkInterface *i);
	virtual IOReturn disable(IONetworkInterface *i);
	virtual bool attachInterface(IONetworkInterface **i, bool reg);
	virtual void detachInterface(IONetworkInterface *i, bool sync);
	virtual IONetworkInterface * createInterface();
	virtual bool configureInterface(IONetworkInterface *i);
	virtual IOReturn getHardwareAddress(IOEthernetAddress *a);
	virtual IOReturn requestPacketTx(void* a0, unsigned int a1);
	virtual void * getHardwareAddressForInterface(IO80211Interface* a0, IOEthernetAddress* a1);
	virtual void * inputMonitorPacket(__mbuf* a0, unsigned int a1, void* a2, unsigned long a3);
	virtual void * outputRaw80211Packet(IO80211Interface* a0, __mbuf* a1);
	virtual void * outputActionFrame(IO80211Interface* a0, __mbuf* a1);
	virtual IOReturn bpfOutputPacket(OSObject* a0, unsigned int a1, __mbuf* a2);
	virtual IOReturn monitorModeSetEnabled(IO80211Interface* a0, bool a1, unsigned int a2);
	virtual void * getNetworkInterface(void);
	virtual void * getPrimarySkywalkInterface(void);
	virtual IOReturn apple80211_ioctl(IO80211Interface* a0, IO80211VirtualInterface* a1, __ifnet* a2, unsigned long a3, void* a4);
	virtual void * apple80211_ioctl(IO80211SkywalkInterface* a0, unsigned long a1, void* a2);
	virtual void * apple80211_ioctl(IO80211Interface* a0, __ifnet* a1, unsigned long a2, void* a3);
	virtual IOReturn apple80211Request(unsigned int a0, int a1, IO80211Interface* a2, void* a3);
	virtual IOReturn apple80211VirtualRequest(unsigned int a0, int a1, IO80211VirtualInterface* a2, void* a3);
	virtual void * apple80211SkywalkRequest(unsigned int a0, int a1, IO80211SkywalkInterface* a2, void* a3);
	virtual IOReturn stopDMA(void);
	virtual UInt32 hardwareOutputQueueDepth(IO80211Interface* a0);
	virtual IOReturn performCountryCodeOperation(IO80211Interface* a0, IO80211CountryCodeOp a1);
	virtual void * useAppleRSNSupplicant(IO80211Interface* a0);
	virtual void * useAppleRSNSupplicant(IO80211VirtualInterface* a0);
	virtual void * dataLinkLayerAttachComplete(IO80211Interface* a0);
	virtual IOReturn enableFeature(IO80211FeatureCode a0, void* a1);
	virtual IOReturn setVirtualHardwareAddress(IO80211VirtualInterface* a0, ether_addr* a1);
	virtual IOReturn enableVirtualInterface(IO80211VirtualInterface* a0);
	virtual IOReturn disableVirtualInterface(IO80211VirtualInterface* a0);
	virtual void * requiresExplicitMBufRelease(void);
	virtual void * flowIdSupported(void);
	virtual void * requestFlowQueue(FlowIdMetadata const* a0);
	virtual void * releaseFlowQueue(IO80211FlowQueue* a0);
	virtual void * getLogPipes(CCPipe** a0, CCPipe** a1, CCPipe** a2);
	virtual void * enablePacketTimestamping(void);
	virtual void * disablePacketTimestamping(void);
	virtual void * selfDiagnosticsReport(int a0, char const* a1, unsigned int a2);
	virtual void * getDataQueueDepth(OSObject* a0);
	virtual void * isAssociatedToMovingNetwork(void);
	virtual void * inputPacket(__mbuf* a0);
	virtual void * apple80211_ioctl_get(IO80211Interface* a0, IO80211VirtualInterface* a1, __ifnet* a2, void* a3);
	virtual void * apple80211_ioctl_get(IO80211SkywalkInterface* a0, void* a1);
	virtual void * apple80211_ioctl_set(IO80211Interface* a0, IO80211VirtualInterface* a1, __ifnet* a2, void* a3);
	virtual void * apple80211_ioctl_set(IO80211SkywalkInterface* a0, void* a1);
	virtual void * attachInterface(IOSkywalkInterface* a0, IOService* a1);
	virtual void * detachInterface(IOSkywalkInterface* a0, bool a1);
	virtual IO80211VirtualInterface * createVirtualInterface(ether_addr* a0, unsigned int a1);
	virtual void * attachVirtualInterface(IO80211VirtualInterface** a0, ether_addr* a1, unsigned int a2, bool a3);
	virtual void * detachVirtualInterface(IO80211VirtualInterface* a0, bool a1);
	virtual void * enable(IO80211SkywalkInterface* a0);
	virtual void * disable(IO80211SkywalkInterface* a0);
	virtual void * _RESERVEDIO80211Controller0(void);
	virtual void * _RESERVEDIO80211Controller1(void);
	virtual void * _RESERVEDIO80211Controller2(void);
	virtual void * _RESERVEDIO80211Controller3(void);
	virtual void * _RESERVEDIO80211Controller4(void);
	virtual void * _RESERVEDIO80211Controller5(void);
	virtual void * _RESERVEDIO80211Controller6(void);
	virtual void * _RESERVEDIO80211Controller7(void);
	virtual void * _RESERVEDIO80211Controller8(void);
	virtual void * _RESERVEDIO80211Controller9(void);
	virtual void * _RESERVEDIO80211Controller10(void);
	virtual void * _RESERVEDIO80211Controller11(void);
	virtual void * _RESERVEDIO80211Controller12(void);
	virtual void * _RESERVEDIO80211Controller13(void);
	virtual void * _RESERVEDIO80211Controller14(void);
	virtual void * _RESERVEDIO80211Controller15(void);
