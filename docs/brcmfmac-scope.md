# brcmfmac scope (WIF-W6b / MAC-M1): what Linux 7.3 brcmfmac covers on PCIe, and what it does not

Source: Linux v7.3, `drivers/net/wireless/broadcom/brcm80211/{brcmfmac,brcmutil,include}`. Census run with `tools/census/wifi-census.sh <rtw89 tree 864ae83 + patch -7> <linux> brcmfmac`
(same method as ath10k/mt7921: `-fsyntax-only`, empty auto-stubs, planted-header, rtw89-core and stub-effect controls, link census over the objects that compile).

## Which Mac chips the PCIe id table covers

`brcmf_pcie_devid_table[]` is `pcie.c` lines 2735-2766 (all entries are vendor 0x14e4, class "network other", matched with `BRCMF_PCIE_DEVICE`, lines 2719-2733);
the device ids are in `include/brcm_hw_ids.h` lines 75-105. The entries, with the firmware family `driver_data` picks:

| table line | chip / device id | firmware family |
|---|---|---|
| 2736 | 4350 (0x43a3) | WCC |
| 2737 | 4355 (sub-id 0x4355) | WCC |
| 2738 | 4354 raw (0x4354) | WCC |
| 2739 | 4355 (0x43dc) | WCC_SEED |
| 2740 | 4356 (0x43ec) | WCC |
| 2741 | 43567 (0x43d3) | WCC |
| 2742-2743 | 43570 (0x43d9, raw 0xaa31) | WCC |
| 2744 | 4358 (0x43e9) | WCC |
| 2745 | 4359 (0x43ef) | WCC |
| 2746-2749 | 43602 (0x43ba, 2G 0x43bb, 5G 0x43bc, raw 43602) | WCC |
| 2750 | 4364 (0x4464) | WCC_SEED |
| 2751-2754 | 4365 (0x43ca, 2G 0x43cb, 5G 0x43cc, sub-id 0x4365) | BCA |
| 2755-2757 | 4366 (0x43c3, 2G 0x43c4, 5G 0x43c5) | BCA |
| 2758 | 4371 (0x440d) | WCC |
| 2759 | 43596 (0x4415) | CYW |
| 2760 | 4377 (0x4488) | WCC_SEED |
| 2761 | 4378 (0x4425) | WCC_SEED |
| 2762 | 4387 (0x4433) | WCC_SEED |
| 2763 | 43752 (0x449d) | WCC_SEED |
| 2764 | CY 54591 (0x4417) | CYW |

For Macs the relevant rows are 4350, 4355, 4356, 43602, 4364, 4377, 4378 and 4387 (WCC / WCC_SEED). The 4365/4366 rows are BCA (router-class
SoC ops) and 43596/54591 are Cypress (CYW); none of those are Mac parts. Which Mac model carries which chip is not established by the source, and
this note does not claim it.

## BCM4360, BCM4352 and BCM4331 are NOT in it

The id table above has no 4360, 4352 or 4331 entry; neither do `brcm_hw_ids.h` (chip ids, lines 19-59: 4350, 4354, 4355, 4356, 43566/7/9, 43570, 4358,
4359, 43602, 4364, 4365, 4366, 43664/6, 4371, 43751/2, 4377, 4378, 4387 among them) or the chip switch in `chip.c`. A grep of `brcmfmac/*.c` and
`brcm_hw_ids.h` for 4360, 4352 and 4331 finds nothing. (`brcmsmac/aiutils.c` has 4331 ChipControl bit names, but brcmsmac is the separate SoftMAC
driver for the bcma 11n parts, not part of brcmfmac.) This confirms the HANDOFF correction: the "one Broadcom port covers ~70 Macs" line is wrong; Macs with
those three chips need another route (their own Apple kexts on the user's machine).

## Census numbers (local)

- Compile list: 23 files (PCIe + msgbuf protocol + cfg80211 glue + `wcc/core.c` + `brcmutil` d11/utils). Left out with reasons: `sdio.c`, `bcmsdh.c`, `usb.c`,
  `bcdc.c` and `fwsignal.c` (BCDC protocol, SDIO/USB only), `debug.c` (CONFIG_BRCMDBG), `tracepoint.c` (CONFIG_BRCM_TRACING), `of.c` (CONFIG_OF), `acpi.c`, `cyw/*` and `bca/*`
  (other chip families), `wcc/module.c` (module glue). `wcc/core.c` is kept: `fwvid.c` needs the WCC vendor ops for every Mac row above. Kconfig choices a PCIe-only build makes
  are defined for the census (`CONFIG_BRCMFMAC_PCIE`, `CONFIG_BRCMFMAC_PROTO_MSGBUF`).
- Compile: 3 clean, 20 with errors, 124 distinct messages. Controls pass (planted header, rtw89 core.c, stub effect).
- Per-file SPDX over brcmfmac, brcmutil and include: 76 files, all exactly `ISC`; 0 other; the planted GPL-2.0 control is flagged. (ISC, not GPL, so no licence blocker.)
- Link census: only the 3 clean objects compile, 13 distinct undefined symbols, 0 missing. Not meaningful until the compile closes.

What the 20 failing files need (causes, by weight):

1. **net_device API (about 74 of the message-file pairs).** brcmfmac creates real network devices per interface (`alloc_netdev`, `ether_setup`, `netdev_ops`, `ethtool_ops`,
   `priv_destructor`, `needs_free_netdev`, `ieee80211_ptr`, `netif_carrier_*`, `netif_*_queue`, `netif_rx`, `eth_type_trans`, `eth_hw_addr_set`, `dev_net_set`, IFF_*, NETDEV_TX_OK, `ETH_P_LINK_CTL`
   in 18 files). This is the largest gap and a design question for the port (how the 27 side gets frames), not a missing header.
2. **bcma / ssb register constants (about 37)**: `BCMA_CORE_*`, `BCMA_RESET_CTL*`, `SSB_TMSLOW_*`, `SSB_IDHIGH_*` etc. in `chip.c`. They are numeric values from GPL-2.0 Linux headers (`bcma_regs.h`, `ssb_regs.h`):
   the port would write them itself from the values (clean-room), not copy the headers.
3. **platform / misc kernel calls**: `platform_driver_probe`, `dev_get_platdata`, `struct platform_device`, `strreplace`, `kstrtou8_from_user`, `waitqueue_active`, `skb_header_cloned`, `sk_pacing_shift_update`, `struct task_struct`, `struct sockaddr`.
4. **small constants**: `EBADE`, `PCI_VENDOR_ID_BROADCOM`, `PCI_CLASS_NETWORK_OTHER`, `WLAN_CATEGORY_PUBLIC`, `WLAN_PUB_ACTION_VENDOR_SPECIFIC`, `WLAN_OUI_TYPE_WFA_DPP`, `WLAN_AKM_SUITE_WFA_DPP`.
5. **cfg80211 ops signature mismatch** in two places (wdev-based ops initialised with the port's differently typed function pointers).

The real header `linux/platform_data/brcmfmac.h` (the driver's own interface header, ISC-licensed in the tree) is linked from the Linux tree for the census, like the MHI ones.

## Firmware pin (linux-firmware tag 20261124)

Fetch-only, never bundled. Source and method as in `docs/mt7921-firmware.md` (kernel.org `plain/<path>?h=20261124`, sha256 computed by us; WHENCE sha256
`783450053f1668b80783e50dc84ddc1dc17379ee80cd3e7f55e8f77d5359cfdc`).

| file | bytes | sha256 | WHENCE line |
|---|---|---|---|
| `brcm/brcmfmac4350-pcie.bin` | 626140 | `5691d1e0ceb70baf18efb7a0ec6cb84feb9edd2d0700c525b42930c4e7e4b845` | 3197 |
| `brcm/brcmfmac4350c2-pcie.bin` | 623304 | `423c2373faf403ce39c822312f8f4810e63f5b67ea62bfd60552af119591b115` | 3196 |
| `brcm/brcmfmac43602-pcie.bin` | 635449 | `bf4cfc23ee952a3d82ef33a0f5f87853201c98f1bed034876a910f354f37862d` | 3200 |
| `brcm/brcmfmac43602-pcie.ap.bin` | 595472 | `7f735b7254527ce7cae84a854211879a4b85d6a77a92210c4d92bcf12a35618b` | 3201 |
| `brcm/brcmfmac4358-pcie.bin` | 634361 | `f04d8fdc0a0a301ccbbf543a2b470108c64ee341360f3450ed4fa9bbee04337c` | 3199 |
| `brcm/brcmfmac4371-pcie.bin` | 623448 | `ffb7180db84dfa77171ab920412f68bfc801b4c5d0f89252b9effdedafb3ff7c` | 3204 |

Names are those `pcie.c` lines 52-73 request (`BRCMF_FW_DEF`). Licence: the block's line 3206 `Licence: Redistributable. See LICENCE.broadcom_bcm43xx for details.`
with `SPDX-License-Identifier: LicenseRef-LICENCE.broadcom_bcm43xx` on the next line; licence file `LICENSES/LICENCE.broadcom_bcm43xx` at the tag (4178 bytes, sha256
`b16056fc91b82a0e3e8de8f86c2dac98201aa9dc3cbd33e8d38f1b087fcec30d`). This note does not interpret it; fetch-only stands.

**linux-firmware ships no Apple-variant files and nothing for the newer Mac chips.** A listing of `brcm/` at the tag has no `brcmfmac4355*`, `4364*`, `4377*`, `4378*`, `4387*` or
`43752*` file, and WHENCE has no Apple entry. The driver asks for `brcmfmac4355-pcie`, `4355c1`, `4364b2`, `4364b3`, `4377b3`, `4378b1`, `4378b3`, `4387c2` (+ `.clm_blob`, `.txt`
and, for Apple, board-specific names) and those are not in linux-firmware. For the T2 and Apple-silicon parts the firmware, CLM blob and NVRAM text would have to come from the user's own macOS
installation; that is Apple's data, so it is never bundled or re-hosted by NullMoth, and how it is read on the user's machine is a separate decision. Not checked: the 4356 files (WHENCE lists them only as
links to `cypress/cyfmac4356-pcie.bin`), the `.txt` NVRAM files other than the three 4356 board ones, and whether a later tag changes these bytes.
