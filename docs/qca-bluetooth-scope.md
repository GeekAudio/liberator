# Qualcomm Bluetooth (QCA61x4, QCA9377, WCN6855, WCN785x) over USB: licence verdict, what the existing loader covers, firmware pin (RWF-S5)

## 1. Licence verdict (SPDX of the Linux 7.3 sources, line 1 of each file)

| file | SPDX | what it is for |
|---|---|---|
| `drivers/bluetooth/btusb.c` | `GPL-2.0-or-later` | USB transport, the QCA ids table and the USB download path (`btusb_setup_qca*`) |
| `drivers/bluetooth/btqca.c` | `GPL-2.0-only` | the HCI-vendor-command (0xFC00 TLV) download used on the serial path |
| `drivers/bluetooth/btqca.h` | `GPL-2.0-only` | its constants |
| `drivers/bluetooth/hci_qca.c` | `GPL-2.0-only` | the UART/serial transport |
| `drivers/bluetooth/btbcm.c` (for comparison) | `GPL-2.0-or-later` | Broadcom's equivalent |

None is BSD, MIT or ISC, so none can be copied into anything NullMoth ships, and there is no compile census to run: the loader is a macOS kext over the system's own Bluetooth stack, not a LinuxKPI port (the stack that
works is macOS's own `IOBluetooth`, driven by a firmware-loader kext plus `BlueToolFixup`, as in `kit/v3-kit.json` for Intel, Broadcom and Realtek and `p1401/community.py` for `BluetoothWCN7850`).
What is allowed is the protocol as facts (request codes, bit values, file names), written from the behaviour; the existing MIT loader already does exactly that.

## 2. Correction to the route (routes/ROUTE-WIFI-QCOM-MTK.md section 5)

The route says the USB chips use the "ROME download sequence (HCI vendor command 0xFC00 TLV, then NVM)". In Linux 7.3 that is the **serial** path (`btqca.c`, for `hci_qca.c`). The **USB** path in `btusb.c` (`btusb_setup_qca`, lines 3768-3850) uses
USB vendor control requests instead: `QCA_GET_TARGET_VERSION` 0x09 (reads rom/patch/ram versions), `QCA_CHECK_STATUS` 0x05 (a status byte: bit 0x80 = patch already updated, bit 0x40 = system config already updated), and `QCA_DFU_DOWNLOAD` 0x01
(the file header goes down a control transfer, the body in 4096-byte bulk writes, 20 ms pause after the header). Firmware names are `qca/rampatch_usb_<rom_version %08x>.bin` and `qca/nvm_usb_<rom_version>[_gf][_<board id %04x>].bin`
(`_gf` for two WCN6855 RAM versions; a board-id suffix when the controller reports one). A chip table maps rom version to Rome 1.0/1.1/2.0/2.1/3.0/3.2, WCN6855 1.0/2.0/2.1 and WCN785x 2.0 (`0x00190200`). No 0xFC00 command is involved on USB.

## 3. The existing loader already speaks this

The community loader `razvanccr/BluetoothWCN7850` v1.0.0 (MIT per the route; the zip we fetch, sha256 `acc9c4352525163050ee7e537f5bb42bd7c03cda5b0ecabd5e9db875a1eb90bd`, 229271 bytes) was read here only by `strings` and its `Info.plist`, not run:
its binary prints `GET_TARGET_VERSION`, `CHECK_STATUS` and `DFU_DOWNLOAD header` failures, builds names with `rampatch_usb_%08x.bin`, and carries the same chip table (Rome 1.0 to 3.2, WCN6855 1.0 to 2.1, WCN785x 2.0).
So the USB logic for all three families looks present. What limits it is the id list in `Info.plist`: it matches 19 USB ids, exactly the 19 ids Linux lists under its "QCA WCN785x chipset" comment. Against the Linux 7.3 QCA USB id lists:

| family (btusb.c flag) | Linux ids | covered by the loader's plist |
|---|---|---|
| ROME (QCA61x4, QCA9377) | 20 | 0 |
| WCN6855 | 36 | 0 |
| WCN785x | 19 | 19 |

(75 ids in all; none of the loader's ids is absent from Linux's.) The route's "effort M" for QCA61x4/QCA9377 is therefore probably "add the 20 + 36 ids to the matching list and test", but that is UNVERIFIED: it needs the Rome and WCN6855 branches of the binary run on real cards, and the firmware files below fetched at install. Census figures are from the machine-readable tables in the two sources, no hardware.
The serial (UART) chips (`hci_qca.c`, e.g. QCA6390 on a UART) are a different case: GPL-only sources, and no macOS serial-HCI transport; the route's recommendation stays "use a dongle".

## 4. Firmware pin (linux-firmware tag 20261124)

Fetch-only, never bundled (driver sourcing policy, tier 2). Source and method as in `docs/mt7921-firmware.md` (kernel.org `plain/<path>?h=20261124`, HTTP 200 for every file, sha256 computed by us from those bytes; WHENCE sha256 `783450053f1668b80783e50dc84ddc1dc17379ee80cd3e7f55e8f77d5359cfdc`).
These are the files the 7.3 USB path asks for, for the three families (19 files):

### Rome (QCA61x4, QCA9377)

| file | bytes | sha256 | WHENCE line |
|---|---|---|---|
| `qca/nvm_usb_00000200.bin` | 1859 | `50cddc73c1a7c90bb3338941785d46088374b2aebf5dd1679c23145e39ad5087` | 5185 |
| `qca/nvm_usb_00000300.bin` | 1857 | `3fcf140df721257b4eebaec882a16ae2e26c36bc58cd93d7f2e9dc183dbad2f7` | 5192 |
| `qca/nvm_usb_00000302.bin` | 1998 | `9ee2cff5bd51523b65c941b72ecf05a8b5e7b9e280c79fa08c70ade7205088a5` | 5196 |
| `qca/nvm_usb_00000302_eu.bin` | 1998 | `a3f530ac97dffa187747780a84eaba7171edc66c6a7ccb5957cc2f456c1175ba` | 5197 |
| `qca/rampatch_usb_00000200.bin` | 54432 | `7551fc3a01fe46514d4da265095aabf07371cf17418a9f238e51b0fc4e83cfc5` | 5184 |
| `qca/rampatch_usb_00000300.bin` | 65776 | `b1c6f20bfd5ab8b3d775ee62d10f9dfb8febc758e7cbef3bd1f0ecd54bac8809` | 5190 |
| `qca/rampatch_usb_00000302.bin` | 68644 | `f0d15f6d7c4ce17270c951287222699c0909bea9028ecb84d2e8be6fa364691e` | 5194 |

### WCN6855

| file | bytes | sha256 | WHENCE line |
|---|---|---|---|
| `qca/nvm_usb_00130200.bin` | 6352 | `f4417e57b6a67df2c0f5050b011a726337edaf6e13d63df8e4f0ccc758d163f7` | 5201 |
| `qca/nvm_usb_00130200_0104.bin` | 6336 | `b1b4b18af79a3151c91f35eaba431776dda9a7f263dd941ddf7dd66370daa2b3` | 5202 |
| `qca/nvm_usb_00130200_0107.bin` | 6420 | `fcbf9da147e9c55a6efb038831065310837834687a46fa37cbc8448fb7d26ac2` | 5203 |
| `qca/nvm_usb_00130201.bin` | 6683 | `2e4c1a764b07fd87c8d7a0dd18bb4c1abfa7a86246429c846a6d7731d36c3679` | 5211 |
| `qca/nvm_usb_00130201_gf.bin` | 6523 | `59052bce0444fc35028aea8a854d31adb738a0ffd6ec5fbd4df54e6cf5475af8` | 5212 |
| `qca/rampatch_usb_00130200.bin` | 188568 | `612c6d9bd01afe7c472589afaf0e4dd95b35ab2a297a7edf2cc6b6697a6d85c1` | 5199 |
| `qca/rampatch_usb_00130201.bin` | 163308 | `10bb07a4c8d0e38d4fae9f6f5c10c51b54308fefe58d5587e3a3bb14b8fdb3c0` | 5209 |

### WCN785x

| file | bytes | sha256 | WHENCE line |
|---|---|---|---|
| `qca/nvm_usb_00190200.bin` | 9470 | `5227dec017672f95d61a4f7791ceb9c00cc87b7147d43acf0a35e2d789fd28be` | 5227 |
| `qca/nvm_usb_00190200_0104.bin` | 9470 | `d7a957ef98b86836a78396b8adef223362103d515a3789121708807e7c744ab0` | 5228 |
| `qca/nvm_usb_00190200_0108.bin` | 9401 | `6dd870b2d9a35e30cea57377b47e66b4edaebe2e118dd8dbd64180f82e3a248d` | 5229 |
| `qca/nvm_usb_00190200_0111.bin` | 9470 | `5739184a7356461552bbe6a8e61017e6562a1d6ddb82f1bda61df33b6293398e` | 5230 |
| `qca/rampatch_usb_00190200.bin` | 250276 | `68e2864f4ef948173ba87bf914824f1b8f8343f0001742e31fef4d3c655b9767` | 5225 |

WHENCE: the block "Driver: btqca - Qualcomm Atheros Bluetooth support for QCA61x4 USB chips" starts at line 5182 and covers all of the above; its licence lines are 5239 `Licence: Redistributable. See LICENSE.QualcommAtheros_ath10k and NOTICE.qca for details`
and the next line `SPDX-License-Identifier: LicenseRef-LICENSE.QualcommAtheros_ath10k`. WHENCE also has `Link:` names that are not separate files: `rampatch_usb_00000201.bin` and `nvm_usb_00000201.bin` (Rome 2.1) point to the 0x200 files, and
`nvm_usb_00190200_0106/0109/010a/010c` point to `_0104`, `_010e/0110/0112` point to the unsuffixed 0x190200 file (the loader lists all of these names; they resolve to the pinned bytes).
Licence files at the tag: `LICENSES/LICENSE.QualcommAtheros_ath10k` (2713 bytes, sha256 `337a55102138d7baa143ee4a4c6c91693e0113fece35d380b2a12109e8c23b3f`) and `LICENSES/NOTICE.qca` (19013 bytes, sha256 `600276e0992c8e5a85300d605fb2db6132ffcf2a21ddcfd0e8566a19e0f491c3`); the top-level `NOTICE.qca` path returns 404.
This note does not interpret the terms; fetch-only stands.

Not pinned: the `qca/QCA2066/` board-specific files (`qca_custom_btfws` in `btusb.c` selects them for rom 0x130201 with board ids 0x030a/0x030b), the serial-chip files (`qca/htbtfw*`, `qca/hpbtfw*`, `nvm_*` without `usb`), and any later tag.
