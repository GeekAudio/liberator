# Wi-Fi and Bluetooth status, 2 December 2026

Offline work only. Every number below was produced today against Linux 7.3 on the build mini and is tied to the commit that recorded it
(lib-gate unless marked rtw89). Nothing here ran on hardware. "Missing" is the link census: undefined symbols the compat layer does not
yet provide. Firmware is fetch-only from linux-firmware tag 20261124 (never bundled), pinned with sha256 in the doc named in each row.

## Realtek rtw89 (RTL8922AE, the shipped 27 path)
- Compile: 24/24 on Linux 7.3 (census mode; memory note at ff77c078). Our Linux/rtw89 tree is 7.3 (only pci.c differs, the DMA-safety edits).
- Link: not a census target; this is the shipped daemon. Compat branch daemon build is byte-identical after patches -1..-7 and again after -10 (rtw89 7cc5ede vs ead9608): 70 of 70 objects.
- Licence: BSD-3 option of the SPDX line, as the product NOTICE already does. The compat guard refuses a patch that relicenses a BSD file (c60b2c5).
- Firmware pin: shipped path, not part of today's pins.
- Next blocker: none for compile. Patches -9 (920f61b) and -10 (213a6fd) add the BAR 0 handshake (ABI 3); `make test-abi3` on the mini: 19 checks, 0 failures.
- Hardware: the Realtek path is unchanged by -9; confirm a real RTL8922AE still attaches with the new kext and daemon.

## MediaTek mt7921 / mt7922 (and mt7925)
- Compile: mt7921 31/31 clean (e7724ba). mt7925 32/32 clean (rtw89 compat-wifi-next a116199, note ff77c078).
- Link: 5 missing of 417 at e7724ba. Patch -8 (8441ed7) supplies those five (pci_enable_device_mem, pci_save_state, pci_restore_state, pcim_iomap_region, device_init_wakeup) as new code; re-run after it: 0 missing of 417 at rtw89 17e627f (team-lead, on the mini).
- Licence verdict: mt76 sources ISC-class, no GPL-only file in the census set; firmware "Redistributable, see LICENCE.mediatek", which forbids shipping it inside a GPL kernel or any form requiring GPL, so it stays a separate fetched file (96da811).
- Firmware pin: docs/mt7921-firmware.md (96da811), 561-byte LICENCE.mediatek at the tag.
- Next blocker: BAR 0. mt7921 needs BAR 0 through the bridge; patch -9 adds it, with the MediaTek PCI ids only as a commented block (6bc4d7f, 920f61b). Adding match ids is the owner's call.
- Hardware: real BAR 0 length, the four personality ids (unconfirmed), firmware load, scan.

## Intel iwlwifi (mvm: AX200/201/210/211; mld: BE200)
- Compile: mvm 69/71, mld 55/63 (634076e). The gaps are mac80211 API the compat lacks (UHR, EML, NPCA, NAN); mvm/rs.c is left out (AX200+ rate scaling is in firmware).
- Link: mvm 145 missing of 724; mld 100 missing of 533 (634076e).
- Licence verdict: in-scope files, 0 GPL-only and 0 without an SPDX line; GPL-only files are left out (dvm tables, tests, vendor-cmd, testmode.h, iwl-devtrace.c, mvm/rs.c) or replaced by our BSD-3 versions (7a8dfda). The planted-GPL control fires.
- Firmware pin: docs/bt-iwlwifi-firmware.md (45022c0). Intel's terms: unmodified redistribution only, no reverse engineering.
- Next blocker: the mac80211 gaps above, then the 245 combined missing link symbols (145 + 100).
- Hardware: firmware load per BE200 board revision (bz/gl steps), scan, WPA2 join.

## Qualcomm ath10k / ath11k / ath12k
- Compile: ath10k 22/22, ath11k 34/34, ath12k 49/49; MHI and QMI helpers 6/6 each (d99b7bb at rtw89 41e9d79).
- Link missing: ath10k 16 of 356, ath11k 59 of 581, ath12k 78 of 807 (same commit).
- Licence verdict: ship blocker for ath11k and ath12k. Linux drivers/bus/mhi/host and drivers/soc/qcom/qmi_* are GPL-2.0, so about 16 entry points plus a small QRTR router need clean-room versions. ath10k has no such file.
- Firmware pin: docs/ath10k-firmware.md (1d14bb9), LicenseRef-LICENSE.QualcommAtheros_ath10k, which one SPDX line covers for all four files. ath11k and ath12k firmware are not pinned.
- Next blocker: the clean-room MHI and QMI plus QRTR for ath11k/12k; for ath10k the 16 missing symbols (of_property_read_*, devm_nvmem_cell_get, cpu_latency_qos_*, five mac80211 compat).
- Hardware: ath10k first on a QCA6174 or QCA9377 card; none of the three has run.

## Broadcom brcmfmac (PCIe FullMAC)
- Compile: 3/23 at 359c1fc; 22/23 at 8cdf833 with a census-only net_device overlay. Only cfg80211.c fails (7.3 cfg80211_ops take wireless_dev and link_id).
- Link: 68 missing of 252, 21 of them the net_device surface (8cdf833).
- Licence verdict: ISC. 76 files, all exactly ISC, 0 other; the planted GPL control is flagged (359c1fc). The bcma/ssb register constants (about 37) are GPL-header values and would be written clean-room.
- Firmware pin: docs/brcmfmac-scope.md (359c1fc), LicenseRef-LICENCE.broadcom_bcm43xx.
- Next blocker: a net_device layer in the daemon (25 functions, 14 members, plan in docs/brcmfmac-netdev-plan.md, 8cdf833), then the 7.3 cfg80211 ops signature. brcmfmac has no BCM4360, 4352 or 4331 ids, so those Macs stay on the converted Apple stack.
- Hardware: which Mac model carries which chip is not established by the source; a real 43602 or 4350 Mac is needed for any join.

## Bluetooth
- Qualcomm (QCA61x4, QCA9377, WCN6855, WCN785x over USB): no compile census, since the loader is a kext over the system Bluetooth stack, not a port. Licence verdict (9dcc98f): btusb.c is GPL-2.0-or-later and btqca.c, btqca.h, hci_qca.c are GPL-2.0-only, so none can be copied; the id tables are read as facts. The MIT community loader covers all 75 ids Linux lists. Firmware pinned in docs/qca-bluetooth-scope.md (9dcc98f), LICENSE.QualcommAtheros_ath10k plus NOTICE.qca. Next blocker: the Rome and WCN6855 firmware branches are unverified. Hardware: any QCA USB part. Serial (UART) chips stay "use a dongle".
- MediaTek: firmware pinned (45022c0, same LICENCE.mediatek as the Wi-Fi pairs). No new driver work today; the loader is a pinned community kext. Hardware: MT7921/7922/7925 Bluetooth firmware load.
- Intel: firmware pinned (45022c0). The source trace for BlueToolFixup 2.7.7 and RealtekBluetoothFirmware 1.0.4 in the 27 kit (4f94781) found neither source tree in any searched folder; both are GPL-2.0, so the kit owes source for those exact binaries. Next blocker: locate the source on the build host (not searched). Hardware: AX210/AX211 Bluetooth on 26.5+, the IOGMD panic path.

## What today's commits do not establish
- No hardware ran anything. No row is "works".
- No link census was re-run after patches -9 or -10 (mt7921 was re-run after -8: 0 of 417, rtw89 17e627f).
- The Bluetooth driver-code licence check for MediaTek and Intel is the section below; its Linux SPDX lines are still to be read from the mini's tree.

## Bluetooth driver code: MediaTek and Intel (licence check, 12-02)

### Linux 7.3 files to read (SPDX line 1 of each, from the mini's tree; not read here)
Same method as the Qualcomm check (docs/qca-bluetooth-scope.md): the loaders are kexts over the system Bluetooth stack, so no compile census; the question is only what may be copied.
- MediaTek: `drivers/bluetooth/btmtk.c`, `btmtk.h`, `btmtksdio.c`, `btmtkuart.c`, `btusb.c` (MTK path: `btusb_mtk_*`, the `BTUSB_MEDIATEK` id rows).
- Intel: `drivers/bluetooth/btintel.c`, `btintel.h`, `btintel_pcie.c`, `btintel_pcie.h`, `btusb.c` (Intel path: `btusb_intel_*`, `BTUSB_INTEL_*` rows).
- Shared: `btusb.c` is `GPL-2.0-or-later` per the Qualcomm check (9dcc98f); only its id tables were used there, as facts.
Expected before reading, UNVERIFIED: all GPL-2.0 variants. If so, none is copyable, and the answer is the same as Qualcomm: read id tables and firmware names as facts, write the loader fresh.

### Kexts the kit and the 1401 build use today
| kext | where used | upstream | licence on record |
|---|---|---|---|
| IntelBluetoothFirmware, IntelBluetoothInjector | kit `v3-kit.json` (capped `max_kernel 26.99.99`, so not on 27); 1401 build pin 2.5.0 (`mirror.json`, source a414375) | OpenIntelWireless/IntelBluetoothFirmware; lshbluesky fork v2.5.3 is in the W4 plan | GPL-3.0 (`licenses.json`, NOTICE.md:93) |
| IntelBTPatcher | kit `v3-kit.json` (capped 26.99.99) | shipped from the same OpenIntelWireless project | no row of its own in `licenses.json` or NOTICE.md; assumed the project licence, UNVERIFIED: read its source header |
| BlueToolFixup | kit (27 build 2.7.7, source not found, 4f94781) and the 2.7.2 release zip in 1401 (NOTICE.md:48) | acidanthera (BrcmPatchRAM project) | GPL-2.0 |
| BrcmPatchRAM2/3, BrcmFirmwareData | kit (capped 26.99.99); 1401 build 2.7.3 (NOTICE.md:86) | acidanthera/BrcmPatchRAM | GPL-2.0 |
| SimpleMtkBtFw 1.0.0 (MediaTek BT) | 1401 (`netsupport.py:171`), pinned by sha256 | laobamac | GPL-3.0 (`licenses.json`, NOTICE.md:50) |
| RealtekBluetoothFirmware (not MTK or Intel, listed for completeness) | kit, 27 build 1.0.4 | thegwchr, account gone | GPL-2.0-or-later (NOTICE.md:49) |
| BluetoothWCN7850 | 1401 community list | razvanccr | MIT |

Findings:
- Every Intel and MediaTek Bluetooth kext in use is GPL-2.0 or GPL-3.0. None is permissive, so none can be folded into our BSD-3 code; they are shipped or fetched as separate binaries with their notices.
- Open: IntelBTPatcher has no licence row. SimpleMtkBtFw is GPL-3.0 while BlueToolFixup, which it requires, is GPL-2.0-only if the repo says "only": mixing in one install is separate files, not one binary, so no change, but read the BlueToolFixup header for "or later".
- The 27 kit's BlueToolFixup and Realtek builds still have no source tree on any searched machine (4f94781), which is a source-offer gap for GPL binaries.
