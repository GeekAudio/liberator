/*
 * net.h
 * RTW89 for macOS
 *
 * net_device (as the NAPI anchor), NAPI, Ethernet/IP/UDP/ARP headers and helpers, ethtool.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_NET_H
#define LKPI_NET_H
#include <lkpi/types.h>
#include <lkpi/bits.h>
#include <lkpi/sync.h>
#include <lkpi/mem.h>
#include <lkpi/misc.h>
#include <lkpi/skb.h>

#define ETH_ALEN 6
#define ETH_TLEN 2
#define ETH_HLEN 14
#define ETH_ZLEN 60
#define ETH_DATA_LEN 1500
#define ETH_FRAME_LEN 1514
#define ETH_FCS_LEN 4
#define ETH_MIN_MTU 68
#define ETH_MAX_MTU 0xFFFFU
#define ETH_GSTRING_LEN 32
#define IFNAMSIZ 16
#define NETDEV_ALIGN 32

#define ETH_P_LOOP 0x0060
#define ETH_P_IP 0x0800
#define ETH_P_8021Q 0x8100
#define ETH_P_ARP 0x0806
#define ETH_P_IPX 0x8137
#define ETH_P_IPV6 0x86DD
#define ETH_P_PAE 0x888E
#define ETH_P_TDLS 0x890D
#define ETH_P_80221 0x8917
#define ETH_P_AARP 0x80F3
#define ETH_P_PREAUTH 0x88C7
#define ETH_P_802_3_MIN 0x0600
#define ETH_P_802_3 0x0001
#define ETH_P_802_2 0x0004

struct ethhdr { u8 h_dest[ETH_ALEN]; u8 h_source[ETH_ALEN]; __be16 h_proto; } __packed;
_Static_assert(sizeof(struct ethhdr) == ETH_HLEN, "struct ethhdr must be exactly 14 bytes on the wire");

static inline struct ethhdr *eth_hdr(const struct sk_buff *s) { return (struct ethhdr *)skb_mac_header(s); }

static inline void ether_addr_copy(u8 *dst, const u8 *src) { memcpy(dst, src, ETH_ALEN); }
static inline bool ether_addr_equal(const u8 *a, const u8 *b) { return memcmp(a, b, ETH_ALEN) == 0; }
static inline void eth_zero_addr(u8 *addr) { memset(addr, 0x00, ETH_ALEN); }
static inline void eth_broadcast_addr(u8 *addr) { memset(addr, 0xFF, ETH_ALEN); }

static inline bool is_zero_ether_addr(const u8 *a)
{
	return (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]) == 0;
}

static inline bool is_broadcast_ether_addr(const u8 *a)
{
	return (a[0] & a[1] & a[2] & a[3] & a[4] & a[5]) == 0xFF;
}

static inline bool is_multicast_ether_addr(const u8 *a) { return (a[0] & 0x01) != 0; }

static inline bool is_unicast_ether_addr(const u8 *a) { return !is_multicast_ether_addr(a); }

static inline bool is_valid_ether_addr(const u8 *a)
{
	return !is_multicast_ether_addr(a) && !is_zero_ether_addr(a);
}

static inline void eth_random_addr(u8 *addr)
{
	get_random_bytes(addr, ETH_ALEN);
	addr[0] &= 0xFE;
	addr[0] |= 0x02;
}

#define ETHTOOL_FWVERS_LEN 32
#define ETHTOOL_BUSINFO_LEN 32

#define ARPHRD_ETHER 1
#define ARPOP_REQUEST 1
#define ARPOP_REPLY 2

struct arphdr {
	__be16 ar_hrd;
	__be16 ar_pro;
	u8 ar_hln;
	u8 ar_pln;
	__be16 ar_op;
} __packed;
_Static_assert(sizeof(struct arphdr) == 8, "struct arphdr must be exactly 8 bytes: the firmware parses it");

#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__,
	       "struct iphdr's bitfield order here is little-endian; see the comment above");
struct iphdr {
	u8 ihl : 4;
	u8 version : 4;
	u8 tos;
	__be16 tot_len;
	__be16 id;
	__be16 frag_off;
	u8 ttl;
	u8 protocol;
	__sum16 check;
	__be32 saddr;
	__be32 daddr;

} __packed;
_Static_assert(sizeof(struct iphdr) == 20, "struct iphdr must be the 20-byte fixed IPv4 header");

struct udphdr {
	__be16 source;
	__be16 dest;
	__be16 len;
	__sum16 check;
} __packed;
_Static_assert(sizeof(struct udphdr) == 8, "struct udphdr must be exactly 8 bytes");

static inline struct iphdr *ip_hdr(const struct sk_buff *s) { return (struct iphdr *)skb_network_header(s); }
static inline struct udphdr *udp_hdr(const struct sk_buff *s) { return (struct udphdr *)skb_transport_header(s); }

/* traffic-control setup types (net/pkt_sched.h): drivers name them in ndo/mac80211 net_setup_tc callbacks and refuse the ones they lack */
enum tc_setup_type {
	TC_SETUP_QDISC_MQPRIO,
	TC_SETUP_CLSU32,
	TC_SETUP_CLSFLOWER,
	TC_SETUP_CLSMATCHALL,
	TC_SETUP_CLSBPF,
	TC_SETUP_BLOCK,
	TC_SETUP_FT,
};
/* ethtool string sets (ETH_SS_*), as in Linux; the daemon has no ethtool, drivers only name them in callbacks */
struct ethtool_stats {
	u32 cmd;
	u32 n_stats;
	u64 data[];
};
enum ethtool_stringset { ETH_SS_TEST = 0, ETH_SS_STATS = 1, ETH_SS_PRIV_FLAGS = 2 };
typedef u64 netdev_features_t;
/* the feature bits mt76 names; positions as in Linux (the daemon has no netdev features to act on) */
#define NETIF_F_SG ((netdev_features_t)1 << 0)
#define NETIF_F_IP_CSUM ((netdev_features_t)1 << 1)
#define NETIF_F_HW_CSUM ((netdev_features_t)1 << 3)
#define NETIF_F_IPV6_CSUM ((netdev_features_t)1 << 4)
#define NETIF_F_HIGHDMA ((netdev_features_t)1 << 5)
#define NETIF_F_FRAGLIST ((netdev_features_t)1 << 6)
#define NETIF_F_GRO ((netdev_features_t)1 << 14)
#define NETIF_F_RXHASH ((netdev_features_t)1 << 28)
#define NETIF_F_RXCSUM ((netdev_features_t)1 << 29)

struct net_device {
	char name[IFNAMSIZ];
	netdev_features_t features;
	unsigned int priv_size;
	void *priv;
	bool threaded;	/* NAPI threaded polling flag; the daemon polls in its own thread regardless */
};

static inline void *netdev_priv(const struct net_device *dev) { return dev->priv; }

#define NAPI_POLL_WEIGHT 64

#define LKPI_NAPI_SCHED 0
#define LKPI_NAPI_DISABLE 1
#define LKPI_NAPI_POLLING 2

#define LKPI_NAPI_MISSED 3

struct napi_struct {
	unsigned long state;
	int weight;
	int (*poll)(struct napi_struct *napi, int budget);
	struct net_device *dev;
	wait_queue_head_t idle;
	void *thread;
};

static inline bool napi_is_scheduled(const struct napi_struct *n)
{
	return (smp_load_acquire(&n->state) & BIT(LKPI_NAPI_SCHED)) != 0;
}

void netif_napi_add_weight(struct net_device *dev, struct napi_struct *napi,
			   int (*poll)(struct napi_struct *, int), int weight);
void netif_napi_del(struct napi_struct *napi);
void napi_enable(struct napi_struct *napi);
void napi_disable(struct napi_struct *napi);
void napi_synchronize(const struct napi_struct *napi);
bool napi_schedule_prep(struct napi_struct *napi);
void __napi_schedule(struct napi_struct *napi);

bool napi_complete_done(struct napi_struct *napi, int work_done);

/* Frames the wifi stack hands to the host network stack (data frames already in 802.3 form). The daemon has no such stack bound yet:
 * the frame is counted and dropped, and the count is lkpi_napi_gro_dropped(). */
struct sk_buff;
int napi_gro_receive(struct napi_struct *napi, struct sk_buff *skb);
void netif_receive_skb_list(struct list_head *head);
int netif_receive_skb(struct sk_buff *skb);
static inline int dev_set_threaded(struct net_device *dev, bool threaded) { dev->threaded = threaded; return 0; }
unsigned lkpi_napi_gro_dropped(void);

struct net_device *alloc_netdev_dummy(int sizeof_priv);
void free_netdev(struct net_device *dev);

static inline void netif_napi_add(struct net_device *dev, struct napi_struct *napi,
				  int (*poll)(struct napi_struct *, int))
{
	netif_napi_add_weight(dev, napi, poll, NAPI_POLL_WEIGHT);
}

static inline void netif_napi_add_tx(struct net_device *dev, struct napi_struct *napi,
				     int (*poll)(struct napi_struct *, int))
{
	netif_napi_add_weight(dev, napi, poll, NAPI_POLL_WEIGHT);
}

static inline bool napi_schedule(struct napi_struct *n)
{
	if (napi_schedule_prep(n)) {
		__napi_schedule(n);
		return true;
	}
	return false;
}

static inline bool napi_complete(struct napi_struct *n) { return napi_complete_done(n, 0); }

#endif
