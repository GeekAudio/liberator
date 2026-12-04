# brcmfmac: the net_device gap and how the daemon could back it

brcmfmac is a FullMAC driver: the firmware does 802.11 (scan, auth, association, crypto), and the host driver talks to the stack through Linux
network devices carrying 802.3 frames. The rtw89 compat is mac80211-only (a SoftMAC model: the host builds 802.11 frames). This note counts what brcmfmac
needs on the net_device side, from the Linux 7.3 sources and the census, and proposes how the daemon's existing frame bridge could carry it.
Numbers are from the 21 PCIe files the census compiles (`btcoex cfg80211 chip common commonring core dmi feature firmware flowring fweh fwil fwvid msgbuf p2p pcie pno proto vendor xtlv wcc/core`).

## The surface brcmfmac uses (counted from the sources)

**Functions (25 distinct names; calls in brackets).**
- Device lifecycle: `alloc_netdev` [2], `ether_setup` (passed as the setup callback), `register_netdev` [2], `unregister_netdev` [1], `free_netdev` [4], `dev_net_set` [1], `rtnl_lock` / `rtnl_unlock` [3 each].
- Data path: `netif_rx` [1], `eth_type_trans` [3], `netif_stop_queue` [4], `netif_wake_queue` [2], `netif_queue_stopped` [1], `dev_kfree_skb` [4] and `dev_kfree_skb_any` [4] (already in the compat).
- Link state: `netif_carrier_on` [1], `netif_carrier_off` [3], `netif_carrier_ok` [2].
- Address handling: `eth_hw_addr_set` [3], `eth_platform_get_mac_address` [1], `netdev_mc_count` [1], `netdev_for_each_mc_addr` [1], `ether_addr_equal_unaligned` [1]; `eth_broadcast_addr`, `eth_zero_addr`, `eth_random_addr`, `eth_hdr`, `ether_addr_equal` already exist.
- Accessor already present: `netdev_priv` [75 uses].

**`struct net_device` members (14).** `name` (exists, 11 uses), `stats` (8; the five counters brcmfmac bumps), `netdev_ops` (8), `ieee80211_ptr` (7), `flags` (3), `priv_destructor` (2),
`needs_free_netdev` (2), `features` (exists), `dev_addr` (2), `type` (1), `reg_state` (1), `needed_headroom` (1), `name_assign_type` (1), `ethtool_ops` (1), `addr_assign_type` (1).

**Op tables.** `net_device_ops` with 5 entries (`ndo_open`, `ndo_stop`, `ndo_start_xmit`, `ndo_set_mac_address`, `ndo_set_rx_mode`; a second table with 3 for the monitor interface); `ethtool_ops` with 1 (`get_drvinfo`).

**Constants (15).** `NETDEV_TX_OK`, `NETIF_F_IP_CSUM` (exists), `NETDEV_UP`/`DOWN`, `NET_NAME_UNKNOWN`, `NET_ADDR_RANDOM`, `IFF_UP`/`PROMISC`/`ALLMULTI`, `PACKET_OTHERHOST`/`MULTICAST`, `NETREG_REGISTERED`, `ETH_P_LINK_CTL` (firmware event frames, 18 files), `ARPHRD_IEEE80211_RADIOTAP`.

**What the census saw.** Before the overlay: 74 of the error lines were this surface. The census now declares it (census overlay `lkpi/brcm_kapi.h`, plus the 14 members in a private copy of `lkpi/net.h`,
so no change to the shipped daemon): compile went from 3 of 23 clean to 22 of 23.

## What is missing at link time (census link run, 22 objects)

252 distinct undefined symbols, 68 not provided. 21 of the 68 are brcmfmac's own (from `cfg80211.c`, which does not compile yet, and from the left-out `bca`/`cyw` vendor ops). Of the other 47, **21 are this net_device surface**
(`alloc_netdev`, `ether_setup`, `register_netdev`, `unregister_netdev`, `netif_rx`, `eth_type_trans`, `eth_hw_addr_set`, `eth_platform_get_mac_address`, `dev_net_set`, the six `netif_*` queue/carrier calls,
`netdev_mc_count`, the two multicast iterators, `rtnl_lock`/`rtnl_unlock`, `ether_addr_equal_unaligned`). The rest are general kernel calls (`request_firmware_nowait`, `firmware_request_nowait_nowarn`, `ioremap`/`iounmap`, five
`pci_*` calls, `device_release_driver`, `device_wakeup_enable`, `simple_open`, `nla_put*`, `strreplace`, `gcd`, `get_unaligned_be24`, `get_random_u32_inclusive`, `skb_header_cloned`, `sk_pacing_shift_update`,
`waitqueue_active`, `kstrtou8_from_user`, `bcm47xx_nvram_*`) and `linuxkpi_wiphy_new` (the wiphy allocator, which brcmfmac reaches through a cfg80211 path the compat names differently).

## How the daemon's existing network path could back it

`Daemon/rt/up/lkpi_up_netif.c` already is a frame bridge: `struct lkpi_up_l2_ops` (`lkpi_up.h:44`) gives the daemon an Ethernet-frame mailbox to the kernel side: `tx_pop(ctx, frame, cap)` hands the daemon one frame from the host
stack, `rx_push(ctx, frame, len)` gives the host stack one, `link_up(ctx, bssid, channel, freq)` announces the link. `lkpi_up_l2_run` loops on these and, for the SoftMAC case, wraps each frame in 802.11 (`lkpi_up_data_tx`) and
decapsulates received ones (`up_l2_rx`/`up_l2_box_put`, a 1024-slot ring of 1600-byte frames). A FullMAC driver needs exactly the two ends of that loop without the 802.11 wrapping in the middle:

| Linux side | daemon side |
|---|---|
| `ndev->netdev_ops->ndo_start_xmit(skb, ndev)` | a pump calls `ops->tx_pop`, builds an skb around the 802.3 frame, calls `ndo_start_xmit` (honours `netif_stop_queue`/`wake_queue`: stop means the pump stops popping) |
| `netif_rx(skb)` after `eth_type_trans` | copy the frame into the existing ring (`up_l2_box_put` shape), drained by `ops->rx_push` |
| `netif_carrier_on/off`, `register_netdev` | `ops->link_up` and a link-down signal; `register_netdev` creates the one daemon-side interface and calls `ndo_open` |
| `eth_hw_addr_set`, `ndo_set_mac_address`, `ndo_set_rx_mode`, mc list | MAC and filter state reported to the host side (the host interface already has a MAC); multicast list can start as "accept all" |
| `stats` counters | surfaced through the existing counters (`lkpi_up_netif_counts` shape) |

Two things differ from the SoftMAC path and are not just plumbing. (1) **Association is driven through cfg80211 `connect`, not by `lkpi_up_join`.** brcmfmac implements 46 `cfg80211_ops` (connect, disconnect, scan, add_key, set_pmk, get_station, start_ap, mgmt_tx, ...);
the daemon must call `connect` with SSID, BSSID hint, and key material and then wait for the `cfg80211_connect_done` callback that brcmfmac raises from its firmware-event worker. The compat's `cfg80211_ops` also does not match 7.3's signatures for ten of these
(del_station, change_station, get_station, dump_station, add_key, get_key, del_key, set_default_key, mgmt_tx and remain_on_channel take a `wireless_dev` or `int link_id` in 7.3; this is the 10 remaining census errors in `cfg80211.c`).
(2) **Crypto is the firmware's.** WPA2/WPA3 key handshakes stay in the daemon's wpa code (`lkpi_up_wpa.c`) only if brcmfmac is told to offload nothing; otherwise `set_pmk` hands the PMK to the firmware (`BRCMF_FEAT_...` offload). Which one is chosen decides whether `lkpi_up_wpa.c` is reused at all.

## Effort, in functions

| piece | functions | note |
|---|---|---|
| net_device shell: `alloc_netdev`, `ether_setup`, `register_netdev`, `unregister_netdev`, `free_netdev`, `dev_net_set`, `rtnl_lock`, `rtnl_unlock` | 8 | `net_device` gets the 14 members; `priv_destructor` and `needs_free_netdev` on free |
| data path: `netif_rx`, `eth_type_trans`, queue stop/wake/stopped, `skb_header_cloned`, `sk_pacing_shift_update` | 7 | the two pumps (tx_pop to `ndo_start_xmit`, ring to `rx_push`) are new daemon code, a sibling of `lkpi_up_l2_run` (about 2 functions) |
| link and address: `netif_carrier_on/off/ok`, `eth_hw_addr_set`, `eth_platform_get_mac_address`, `netdev_mc_count` + iterator (2), `ether_addr_equal_unaligned` | 9 | mostly state setters; multicast can be a stub that says "all" |
| cfg80211 side: the wiphy/wdev registration (`linuxkpi_wiphy_new` path), 10 signature fixes in the compat ops, `cfg80211_*` event calls (about 24 distinct, from `connect_done` to `scan_done`), and a daemon-side `connect` driver | about 40 | the bigger half; the signature fixes touch the shipped compat (an rtw89 patch, through the guard) |
| general kernel calls found by the link census (firmware loader x2, ioremap x2, pci x5, `nla_put*` x2, misc x13) | about 24 | many already exist for ath/iwl work; the firmware loader is the same piece ath10k needs |

So: about 24 functions for the net_device surface proper (8 + 7 + 9, of which about 8 are one-line stubs) plus 2 daemon pump functions; about 40 more for the cfg80211 side; about 24 general ones shared with the other ports.
Nothing in this note is built or run; the numbers are counts from the sources and the census.

## Not decided here

Whether FullMAC association reuses the daemon's WPA code or offloads to the firmware; whether the monitor interface (`brcmf_netdev_ops_mon`, radiotap) is wanted at all (it can be left out); whether the host side shows one interface or one per virtual interface (brcmfmac can create several).
