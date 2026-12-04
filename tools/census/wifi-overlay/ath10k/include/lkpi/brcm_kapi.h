/*
 * brcm_kapi.h
 * RTW89 for macOS
 *
 * Declarations the brcmfmac census needs on top of the port layer: the network-device surface brcmfmac uses (a FullMAC driver owns a net_device),
 * a few kernel helpers and the bcma / ssb register constants. Census only: it is included by the census pre-include when the run is brcmfmac
 * (NMX_CENSUS_BRCMFMAC) and is not part of any patch to the port. Declarations only, no behaviour.
 *
 * Written for this port from the public API (names, argument order, values); no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef NMX_BRCM_KAPI_H
#define NMX_BRCM_KAPI_H
#ifdef NMX_CENSUS_BRCMFMAC

struct net;
struct sk_buff;
struct device;
struct wiphy;

/* ---- net_device surface (members are added to a private copy of lkpi/net.h by the census, see wifi-census.sh) ---- */
typedef enum { NETDEV_TX_OK = 0, NETDEV_TX_BUSY = 0x10 } netdev_tx_t;
struct ethtool_drvinfo { char driver[32]; char version[32]; char fw_version[32]; char bus_info[32]; };
struct ethtool_ops { void (*get_drvinfo)(struct net_device *dev, struct ethtool_drvinfo *info); };
struct net_device_ops {
	int (*ndo_open)(struct net_device *dev);
	int (*ndo_stop)(struct net_device *dev);
	netdev_tx_t (*ndo_start_xmit)(struct sk_buff *skb, struct net_device *dev);
	int (*ndo_set_mac_address)(struct net_device *dev, void *addr);
	void (*ndo_set_rx_mode)(struct net_device *dev);
};
struct sockaddr { unsigned short sa_family; char sa_data[14]; };

#define NET_NAME_UNKNOWN 0
#define NET_ADDR_RANDOM 1
#define IFF_UP 0x1
#define IFF_PROMISC 0x100
#define IFF_ALLMULTI 0x200
#define PACKET_MULTICAST 2
#define PACKET_OTHERHOST 3
#define NETREG_REGISTERED 1
#define NETDEV_UP 1
#define NETDEV_DOWN 2
#define ARPHRD_IEEE80211_RADIOTAP 803
#define ETH_P_LINK_CTL 0x886c
#define EBADE 52

struct net_device *alloc_netdev(int sizeof_priv, const char *name, unsigned char name_assign_type, void (*setup)(struct net_device *));
void ether_setup(struct net_device *dev);
int register_netdev(struct net_device *dev);
void unregister_netdev(struct net_device *dev);
void free_netdev(struct net_device *dev);
int netif_rx(struct sk_buff *skb);
__be16 eth_type_trans(struct sk_buff *skb, struct net_device *dev);
void eth_hw_addr_set(struct net_device *dev, const u8 *addr);
void dev_net_set(struct net_device *dev, struct net *net);
void netif_stop_queue(struct net_device *dev);
void netif_wake_queue(struct net_device *dev);
bool netif_queue_stopped(const struct net_device *dev);
void netif_carrier_on(struct net_device *dev);
void netif_carrier_off(struct net_device *dev);
bool netif_carrier_ok(const struct net_device *dev);
int netdev_mc_count(const struct net_device *dev);
struct netdev_hw_addr *lkpi_netdev_mc_first(struct net_device *dev);
struct netdev_hw_addr *lkpi_netdev_mc_next(struct net_device *dev, struct netdev_hw_addr *ha);
#define netdev_for_each_mc_addr(ha, dev) for ((ha) = lkpi_netdev_mc_first(dev); (ha); (ha) = lkpi_netdev_mc_next((dev), (ha)))
int eth_platform_get_mac_address(struct device *dev, u8 *mac_addr);

/* ---- small kernel helpers brcmfmac calls ---- */
bool skb_header_cloned(const struct sk_buff *skb);
void sk_pacing_shift_update(struct sock *sk, int val);
bool waitqueue_active(struct wait_queue_head *wq_head);
char *strreplace(char *str, char old, char new);
int kstrtou8_from_user(const char __user *s, size_t count, unsigned int base, u8 *res);
struct task_struct { int pid; };
extern struct task_struct *current;

char *strnstr(const char *haystack, const char *needle, size_t len);
char *strchrnul(const char *s, int c);
u32 get_unaligned_be24(const void *p);
unsigned long gcd(unsigned long a, unsigned long b);
int device_wakeup_enable(struct device *dev);
#define SET_NETDEV_DEV(net, pdev) ((void)(net), (void)(pdev))
resource_size_t pci_resource_start(struct pci_dev *dev, int bar);
#define PCI_DEVICE_SUB(vend, dev, subvend, subdev) .vendor = (vend), .device = (dev), .subvendor = (subvend), .subdevice = (subdev)
struct firmware;
struct module;
int firmware_request_nowait_nowarn(struct module *module, const char *name, struct device *device, gfp_t gfp, void *context,
				   void (*cont)(const struct firmware *fw, void *context));
void *bcm47xx_nvram_get_contents(size_t *val_len);
void bcm47xx_nvram_release_contents(void *nvram);

#define module_param_string(name, string, len, perm)
/* ---- platform device, as far as common.c's optional board-data hook goes ---- */
struct platform_device { const char *name; int id; struct device dev; };
void *dev_get_platdata(const struct device *dev);
int platform_driver_probe(struct platform_driver *drv, int (*probe)(struct platform_device *));

/* ---- constants: PCI, 802.11 / WFA ---- */
#define PCI_VENDOR_ID_BROADCOM 0x14e4
#define PCI_CLASS_NETWORK_OTHER 0x0280
#define WLAN_CATEGORY_PUBLIC 4
#define WLAN_PUB_ACTION_VENDOR_SPECIFIC 9
#define WLAN_OUI_TYPE_WFA_DPP 0x1a
#define WLAN_AKM_SUITE_WFA_DPP 0x506f9a02

/* ---- bcma core ids and register offsets / bits (spec values) ---- */
#define BCMA_CORE_CHIPCOMMON 0x800
#define BCMA_CORE_INTERNAL_MEM 0x80E
#define BCMA_CORE_80211 0x812
#define BCMA_CORE_PMU 0x827
#define BCMA_CORE_SDIO_DEV 0x829
#define BCMA_CORE_ARM_CM3 0x82A
#define BCMA_CORE_PCIE2 0x83C
#define BCMA_CORE_ARM_CR4 0x83E
#define BCMA_CORE_GCI 0x840
#define BCMA_CORE_ARM_CA7 0x847
#define BCMA_CORE_SYS_MEM 0x849
#define BCMA_IOCTL 0x0408
#define BCMA_IOCTL_CLK 0x0001
#define BCMA_IOCTL_FGC 0x0002
#define BCMA_RESET_CTL 0x0800
#define BCMA_RESET_CTL_RESET 0x0001
#define BCMA_CC_CAP_EXT_AOB_PRESENT 0x00000040
#define BCMA_CC_SROM_CONTROL_OTP_PRESENT 0x00000020
#define BCMA_CC_SROM_CONTROL_OTPSEL 0x00000010

/* ---- ssb target/initiator state bits ---- */
#define SSB_TMSLOW_RESET 0x00000001
#define SSB_TMSLOW_REJECT 0x00000002
#define SSB_TMSLOW_CLOCK 0x00010000
#define SSB_TMSLOW_FGC 0x00020000
#define SSB_TMSHIGH_SERR 0x00000001
#define SSB_TMSHIGH_BUSY 0x00000004
#define SSB_IMSTATE_IBE 0x00020000
#define SSB_IMSTATE_TO 0x00040000
#define SSB_IMSTATE_BUSY 0x01800000
#define SSB_IMSTATE_REJECT 0x02000000
#define SSB_IDLOW_INITIATOR 0x00000080
#define SSB_IDHIGH_RCLO 0x0000000F
#define SSB_IDHIGH_RCHI 0x00007000
#define SSB_IDHIGH_RCHI_SHIFT 8

#endif /* NMX_CENSUS_BRCMFMAC */
#endif
