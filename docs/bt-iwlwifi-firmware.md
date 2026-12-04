# Intel Wi-Fi, Intel Bluetooth and MediaTek Bluetooth firmware pin (cards the censuses cover)

Fetch-only, never bundled (driver sourcing policy, tier 2). Companion to `docs/mt7921-firmware.md` (the MediaTek Wi-Fi pairs). The files
come from linux-firmware on the user's machine at install time, pinned to the tag and sha256 below; on a failed fetch the card stays unused.

## Pin (read from the tag, 2026-12-02)

Source `https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git`, tag `20261124` (tag object
`fb38917ad9afbb1df16de8c2d1caa3afbbea312d`). Each file was fetched with `.../plain/<path>?h=20261124` (HTTP 200), hashed with
`shasum -a 256`, and kept in no repo. The sha256 values are ours, computed from the tag's bytes. WHENCE at the tag has sha256
`783450053f1668b80783e50dc84ddc1dc17379ee80cd3e7f55e8f77d5359cfdc`. In the tag the iwlwifi files sit under `intel/iwlwifi/` (WHENCE also
lists a root-level `Link:` to each).

## Which iwlwifi API number

The driver asks for the highest API it knows and walks down to its minimum, so the pin is the highest number that both the tag ships and
7.3 accepts. Read from the 7.3 sources (`iwlwifi/cfg/*.c`, `iwl-drv.c`):

| cards | 7.3 constant | max | file used |
|---|---|---|---|
| AX200 (`cc-a0`), AX201 (`QuZ-a0-hr-b0`) | `IWL_22000_UCODE_API_MAX` (cfg/22000.c) | 77 | `-77.ucode` (the tag has 77 and nothing higher) |
| AX210 (`ty-a0-gf-a0`), AX211 (`so-a0-gf-a0`) | `IWL_AX210_UCODE_API_MAX` (cfg/ax210.c) | 89 | `-89.ucode` (the tag has 89 and nothing higher) |
| BE200 (`bz-b0-fm-c0`), `gl-c0-fm-c0` | `IWL_BZ_UCODE_CORE_MAX` (cfg/bz.c), core numbering, file suffix `-c<core>` | 107 (min 102) | `-c107.ucode`; the tag also ships c108 and c109, which 7.3 does not accept |

Names: 7.3 builds the BE200 name at run time from the MAC type and steps (`iwl-drv.c`: "bz", "gl"), so a retail BE200 asks for
`iwlwifi-bz-b0-fm-c0-c<NNN>.ucode`; the `gl-c0-fm-c0` set was requested as well and is pinned alongside. The `bz-a0-fm-c0` name in
`cfg/bz.c` has no file in the tag. Each AX210/AX211/BE200 also loads `<prefix>.pnvm` (no API number). Not checked: which of the
`bz`/`gl` steps a given BE200 board reports (needs hardware).

### Intel Wi-Fi (`intel/iwlwifi/`)

| file | bytes | sha256 | WHENCE line | WHENCE version |
|---|---|---|---|---|
| `intel/iwlwifi/iwlwifi-cc-a0-77.ucode` | 1368100 | `19db22bb74427b2be3490ea3dcd19f1a4f1821233c9bfdec822be5a10cf8d335` | 960 | 74.3cda2a2c.0 |
| `intel/iwlwifi/iwlwifi-QuZ-a0-hr-b0-77.ucode` | 1406720 | `8f1b9bb98739a402d8414b7855b2c42256550ede329d06947d0f431f538dde77` | 980 | 74.3cda2a2c.0 |
| `intel/iwlwifi/iwlwifi-ty-a0-gf-a0-89.ucode` | 1679180 | `ecea9a005669b81279eef906bfdd62cd8a0356e73dfa01901a16b3aae4356dc8` | 1016 | 86.a67023b2.0 |
| `intel/iwlwifi/iwlwifi-ty-a0-gf-a0.pnvm` | 55020 | `9ec7f36114c68d518f6c34212c3e7959ff60be0d1fae8e774a70cf6d9b7159fd` | 1116 | - |
| `intel/iwlwifi/iwlwifi-so-a0-gf-a0-89.ucode` | 1737112 | `fb3025e8033cd3e5a2872f3edbd475dc7d8a046041def6aae01e8db8cc6f3795` | 1080 | 86.a67023b2.0 |
| `intel/iwlwifi/iwlwifi-so-a0-gf-a0.pnvm` | 55152 | `1597d11ad821a8e0c313c8bcac6201522407b10f60c78740bc057fac7f148d62` | 774 | - |
| `intel/iwlwifi/iwlwifi-bz-b0-fm-c0-c107.ucode` | 2164040 | `75117e1bc7139e1aae3aff8af24a1118ad3f286e9473b547bedfde29868044d1` | 1284 | 107.15d0f7d3k.0 |
| `intel/iwlwifi/iwlwifi-bz-b0-fm-c0.pnvm` | 295356 | `2da92f02418fbde8d8210eb582d9697faa222f8ee2da229e29b8a108ea5c4c5c` | 1288 | - |
| `intel/iwlwifi/iwlwifi-gl-c0-fm-c0-c107.ucode` | 2143296 | `cb33a383c65f3bc3bb19db319f50eedcae07c2ea2e53bfb4c88173d0b51144ed` | 1213 | 107.1b444747.0 |
| `intel/iwlwifi/iwlwifi-gl-c0-fm-c0.pnvm` | 295036 | `f481e3b0403ca43a0a444b01c04fa4d1582868afcb026b1e697905f0039ccfa3` | 1233 | - |

WHENCE: the iwlwifi block starts at line 600 ("Driver: iwlwifi - Intel Wireless Wifi") and its closing licence lines are 1433
`Licence: Redistributable. See LICENCE.iwlwifi_firmware for details` and 1434 `SPDX-License-Identifier: LicenseRef-LICENCE.iwlwifi_firmware`.
Licence file: `LICENSES/LICENCE.iwlwifi_firmware` at the tag (2046 bytes, sha256 `16d5040c7cf851fc693b7542e20870935b99802533ea1bfd231c377a2305e5c5`);
the top-level path returns 404.

## Intel Bluetooth

The btusb/btintel driver picks the file from the controller's own ids (`btintel.c`: `intel/ibt-<hw>-<rev>.sfi` for older parts,
`intel/ibt-<cnvi>-<cnvr>.sfi` for the newer ones), so the right file cannot be known before the card answers. The set pinned is the one for
the generations of the cards above: `ibt-20-*` (AX200), `ibt-19-0-4` (AX201), `ibt-0041-0041` (AX210), `ibt-0040-0041` and `ibt-0040-1020` (AX211),
`ibt-0190-0291` and `ibt-0291-0291` (BE200). This mapping is from the file generations in WHENCE and the driver's naming, not tested on
cards. WHENCE lists further names for some of these as links to the same bytes (for example `ibt-19-16-4` is a link to `ibt-19-0-4`);
those are not pinned separately. Not pinned: the `-iml`, `-pci` and `-usb` variants of `ibt-0190-*` (the PCIe and USB BE200 variants
that `btintel_pcie.c` and the USB path may ask for first); check them when a BE200 is on the bench. The `.ddc` files are tiny default
parameter files (9 bytes for all but one), taken as shipped.

### Intel Bluetooth (`intel/`)

| file | bytes | sha256 | WHENCE line | WHENCE version |
|---|---|---|---|---|
| `intel/ibt-20-1-3.sfi` | 801016 | `fd51628c307a1b03fbd7156f0d2a7f5af67b7202d4f358f5d4d807911982c3cc` | 4470 | BT_CyclonePeak_A0_REL53636 |
| `intel/ibt-20-1-3.ddc` | 9 | `fe272982577efdc289cfe3e8bedafca607c0b7d6c9df1aab1880e22ef930d077` | 4472 | BT_CyclonePeak_A0_REL53636 |
| `intel/ibt-20-0-3.sfi` | 801016 | `fd51628c307a1b03fbd7156f0d2a7f5af67b7202d4f358f5d4d807911982c3cc` | 4466 | BT_CyclonePeak_A0_REL53636 |
| `intel/ibt-20-0-3.ddc` | 9 | `fe272982577efdc289cfe3e8bedafca607c0b7d6c9df1aab1880e22ef930d077` | 4468 | BT_CyclonePeak_A0_REL53636 |
| `intel/ibt-19-0-4.sfi` | 801412 | `2e6a2027b9eeb3aa94255f10752bb828077739104b8be6769c7500322edddfd6` | 4479 | - |
| `intel/ibt-19-0-4.ddc` | 9 | `fe272982577efdc289cfe3e8bedafca607c0b7d6c9df1aab1880e22ef930d077` | 4480 | - |
| `intel/ibt-0041-0041.sfi` | 713792 | `568943aa48fbcbfb9018acdc5d95e7680f23db99157d03a1accc7ec2aea44c96` | 4501 | - |
| `intel/ibt-0041-0041.ddc` | 9 | `fe272982577efdc289cfe3e8bedafca607c0b7d6c9df1aab1880e22ef930d077` | 4502 | - |
| `intel/ibt-0040-0041.sfi` | 721300 | `38fd572c478686917f6a48bae1660129b6a4b53c0e36003bf393b49b3801a059` | 4503 | - |
| `intel/ibt-0040-0041.ddc` | 9 | `fe272982577efdc289cfe3e8bedafca607c0b7d6c9df1aab1880e22ef930d077` | 4504 | - |
| `intel/ibt-0040-1020.sfi` | 764772 | `609b00758870c7f10141221f73c3798c336305df1d312ced4f6de4ed9624491f` | 4517 | - |
| `intel/ibt-0040-1020.ddc` | 9 | `fe272982577efdc289cfe3e8bedafca607c0b7d6c9df1aab1880e22ef930d077` | 4518 | - |
| `intel/ibt-0190-0291.sfi` | 866772 | `cd4c9958d483ec7f2b3ba9decfa4f4d3448113c1f6fc178e46d1fe40bc8db087` | 4551 | - |
| `intel/ibt-0190-0291.ddc` | 9 | `fe272982577efdc289cfe3e8bedafca607c0b7d6c9df1aab1880e22ef930d077` | 4552 | BT_BlazariGfp_S_REL233_24.00.26071.233 |
| `intel/ibt-0291-0291.sfi` | 979432 | `bb816f7c74390073d5c410dc666a7e5b157da8c665a996d1f9fd3a678df21adf` | 4535 | - |
| `intel/ibt-0291-0291.ddc` | 4 | `e0fb10fe29f60607d6507ced3f697492d9611f62c4765feaee59c4bd4101d3e7` | 4536 | BT_BlazarU_S_REL131287_24.90.26441.131287 |

WHENCE lists the `ibt-*` files under "Driver: btusb - Bluetooth USB driver" (line 4414); the block's licence is line 4598
`Licence: Redistributable. See LICENCE.ibt_firmware for details` with `SPDX-License-Identifier: LicenseRef-LICENCE.ibt_firmware`.
Licence file: `LICENSES/LICENCE.ibt_firmware` at the tag (2040 bytes, sha256 `5181b0b51efc79d5acb2c9bb92042878fdbad97a92114d4ab5e32e2b5b52fce4`).

## MediaTek Bluetooth (the same chips as `docs/mt7921-firmware.md`)

Names from `btmtk.h` at v7.3 (`FIRMWARE_MT7922`, `FIRMWARE_MT7961`, `FIRMWARE_MT7920`, `FIRMWARE_MT7902`).

### MediaTek Bluetooth (`mediatek/`)

| file | bytes | sha256 | WHENCE line | WHENCE version |
|---|---|---|---|---|
| `mediatek/BT_RAM_CODE_MT7922_1_1_hdr.bin` | 517590 | `cedd2d9326dafd5d14f509a8e77a49a8d4fe0571c8a8a34a16242bd41450b6b7` | 6840 | 20261027203403 |
| `mediatek/BT_RAM_CODE_MT7961_1_2_hdr.bin` | 533870 | `7a440a0f7404c73a2f03d8cc0475ac9f7fdc931b494dce37705e7d578153dbae` | 6818 | 20260224111243 |
| `mediatek/BT_RAM_CODE_MT7961_1a_2_hdr.bin` | 494705 | `671d18fd594a73bc4747c1922b17271878c8bb26fa8fd122238e797d52e337e9` | 6796 | 20260224111231 |
| `mediatek/BT_RAM_CODE_MT7902_1_1_hdr.bin` | 509320 | `4f53b5e02fbd933172e18caf952bda410a877eaad00561781528cb4aff58dc38` | 6774 | 20250826211444 |

Each block ends with `Licence: Redistributable. See LICENCE.mediatek for details.`; licence file as in `docs/mt7921-firmware.md`
(`LICENSES/LICENCE.mediatek`, 561 bytes, sha256 `a90d3f66704d85889945fec5525ea77622549da83aced1aac99828383f8f1805`).

Not checked: whether a later tag changes any of these bytes, the Qu-b0/Qu-c0 and `so-a0-hr-b0` sets (AX201 variants and AX211 with an
HR radio that 7.3 also lists), and the other Intel chips' Bluetooth. Re-pin when the fetch list is built.
