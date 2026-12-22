# mt7921 / mt7922 (MT7921, MT7922, RZ608, RZ616) PCIe firmware note

Scope: PCIe cards only. The 7.3 `mt7921/pci.c` also names the MT7920 and MT7902 sets (`MODULE_FIRMWARE`, lines 732-739), so those are pinned
too. The census (`tools/census/wifi-census.sh ... mt7921`) leaves out the SDIO and USB front ends.

Each chip loads two files from `mediatek/`: a ROM patch (`*_patch_mcu_*_hdr.bin`) and the RAM code (`WIFI_RAM_CODE_*`). Names are the
`MT79xx_ROM_PATCH` / `MT79xx_FIRMWARE_WM` defines in `mt76/mt792x.h` at v7.3.

Sourcing: fetch-only, never bundled (driver sourcing policy, tier 2). The files come from the linux-firmware repository on the user's
machine at install time, pinned to the tag and sha256 below. If the fetch fails the Wi-Fi section says so and the card stays unused.

## Pin (read from the tag, 2026-12-02)

Source: `https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git`, tag `20261124` (tag object
`fb38917ad9afbb1df16de8c2d1caa3afbbea312d`, from `git ls-remote --tags`). Each file was fetched with `.../plain/<path>?h=20261124`
(HTTP 200), hashed with `shasum -a 256`, and not kept in any repo. The sha256 values are ours, computed from the tag's bytes.

| file (under `mediatek/`) | chip | bytes | sha256 | WHENCE version |
|---|---|---|---|---|
| `WIFI_MT7922_patch_mcu_1_1_hdr.bin` | MT7922 | 137632 | `5356256c3a361ce6a06165f67cb01b55aecaac0e2f8d2d9cbde6312c4cf1a91c` | 20261027203145a |
| `WIFI_RAM_CODE_MT7922_1.bin` | MT7922 | 1233748 | `ae4dab06cc1849682e254fe97183ed093c51382baca9b3f8a00fd6809ab71884` | 20261027203227 |
| `WIFI_MT7961_patch_mcu_1_2_hdr.bin` | MT7921 | 92192 | `a276c06c2b772adb50b86639d33c82824ff4c21d617feb78caea74c040b873f6` | 20260224110909a |
| `WIFI_RAM_CODE_MT7961_1.bin` | MT7921 | 792036 | `b94217a951518a9c14095765f367bc5dd7698f2dc033941d6f18fc2ebd6a2ab9` | 20260224110949 |
| `WIFI_MT7961_patch_mcu_1a_2_hdr.bin` | MT7920 | 100384 | `a766c4e39815e554c80ce5b1596095ff283a60db93356679fecd6494f71cee23` | 20260224110857a |
| `WIFI_RAM_CODE_MT7961_1a.bin` | MT7920 | 802808 | `3edec74ffe341b917e7fa4ddb2b68851411f2416555f10619a5900fa4b141e6c` | 20260224110939 |
| `WIFI_MT7902_patch_mcu_1_1_hdr.bin` | MT7902 | 119328 | `d73ba9e982f781221a2b9f10c42031f20a9dce046929fc0d55c791a417efe30a` | 20251212032046a |
| `WIFI_RAM_CODE_MT7902_1.bin` | MT7902 | 716944 | `b5958ac72c71fb8405e080f52d378d02b484812b9f1010c8843727056bbfc998` | 20251212032127 |

WHENCE at the tag (sha256 `783450053f1668b80783e50dc84ddc1dc17379ee80cd3e7f55e8f77d5359cfdc`):

- MT7922: `File:` lines 6828 and 6830; `Licence:` line 6833, `SPDX-License-Identifier: LicenseRef-LICENCE.mediatek` line 6834
- MT7921 (the MT7961 pair): `File:` lines 6806 and 6808; `Licence:` line 6811
- MT7920 (the 1a pair): `File:` lines 6784 and 6786; `Licence:` line 6789
- MT7902: `File:` lines 6762 and 6764; `Licence:` line 6767

Each block's licence line reads "Redistributable. See LICENCE.mediatek for details."

Licence file: `LICENSES/LICENCE.mediatek` at the tag (561 bytes, sha256 `a90d3f66704d85889945fec5525ea77622549da83aced1aac99828383f8f1805`);
the top-level path returns 404. It grants redistribution for use with devices containing MediaTek chipsets, but not as part of the
Linux kernel or in any form that would put the files under the GPL or LGPL. This document does not interpret more; the decision
stays fetch-only.

Not checked: the Bluetooth firmware of these cards (`BT_RAM_CODE_*`, separate WHENCE blocks), the older 7.3 fallback names, and whether
a later tag changes the bytes. Re-pin when the fetch list is built.
