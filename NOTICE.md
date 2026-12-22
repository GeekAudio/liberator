# NOTICE - what 1401 is built on

1401 is free, forever: **PolyForm Noncommercial 1.0.0** (`LICENSE`), never for sale. It stands on work other people
gave away, and every piece keeps its own license and credit below.

## Loader dependencies (Rust crates, compiled into `loader1401.efi`, from `loader/Cargo.lock`)

| Crate | License |
|---|---|
| `uefi`, `uefi-raw`, `uefi-macros`, `uguid`, `log`, `bitflags`, `cfg-if`, `bit_field` | MIT or Apache-2.0 |
| `ptr_meta` | MIT |
| `ucs2` | MPL-2.0 |
| build-time only: `syn`, `quote`, `proc-macro2`, `unicode-ident` | MIT or Apache-2.0 (+ Unicode-3.0) |

Test-only, never shipped: QEMU and its EDK2/OVMF firmware (`tests/loader_qemu.py`).

## Vendored source (in `upstream/`, pinned in `upstream/PINNED.json`, unmodified)

| Component | Author | License | Role in 1401 |
|---|---|---|---|
| OpCore Simplify | lzhoang2801 (LICENSE: "Copyright (c) 2024, lzhoang2601") | BSD-3-Clause | The EFI engine: compatibility, SSDTs, kext selection, config.plist. 1401 drives it headlessly and post-processes its output. |
| Hardware Sniffer | lzhoang2801 (same) | BSD-3-Clause | The hardware scan: Report.json plus the ACPI dump. |

Both license texts sit beside the code in `upstream/*/LICENSE`. 1401 never edits upstream files. Every change 1401
makes to their output lives in `p1401/` and is recorded per build as a named rule.

## Code adapted into 1401

| Where | From | License |
|---|---|---|
| `p1401/apple.py`: the recovery protocol, the chunklist format, Apple's EFI ROM public key | OpenCorePkg `Utilities/macrecovery/macrecovery.py`, Copyright (c) 2019, vit9696 (key recovery credited there to zhangyoufu) | BSD-3-Clause |
| `mac/RuntimeCheck/tcc_grant.m`: granting microphone, camera and screen recording through TCC.framework's `TCCAccessSetForBundle` with the `com.apple.private.tcc.manager` entitlement | tccplus, Copyright (c) 2020 Jeremy Legendre, https://github.com/jslegendre/tccplus | MIT |

## Facts cross-checked, no text copied

| Where | Checked against | License of the source |
|---|---|---|
| `p1401/guide.py`: which BIOS settings macOS needs and why | Dortania, *OpenCore Install Guide* | CC BY-NC-SA 4.0. 1401 uses its facts only; every sentence in the guide is 1401's own, because NC-SA text cannot be copied into 1401, which is PolyForm Noncommercial; only facts are taken. |
| `tools/build/kernel_patches_27.py`: the two macOS 27 scheduler checks (thread_invoke and thread_dispatch, "Non-monotonic time") an AMD processor needs removed | The community project GoldenAlcatraz (github.com/dssoftx/GoldenAlcatraz), which identified them | The idea only. Our patches are written independently against the macOS 27 kernel and checked by the tool; no text or bytes are copied. |

## Downloaded at build or run time, verified

| What | From | How it is verified |
|---|---|---|
| OpenCorePkg release (bootloader, drivers, `ocvalidate`) | acidanthera, via the engine's pinned build repo | sha256 recorded in the engine's download history. `ocvalidate` refuses to run without one. |
| Kexts (Lilu, WhateverGreen, AppleALC, itlwm, ...) | Each author's release, chosen by the engine | Each keeps its own license. AppleIGB comes from the engine author's file host and has no sha256 in the engine's list; it is recorded as link-only in `p1401/components.json`. AppleMCEReporterDisabler is no longer downloaded: NullMoth's own `NullMothMCEOff.kext` (Info.plist only) takes its place. |
| VoodooPS2, by acidanthera | The project's `2.3.7` GitHub release (`VoodooPS2Controller-2.3.7-RELEASE.zip`) | **APSL-2.0** (`LICENSE` in the repo; GitHub reports it as NOASSERTION). Distributed unmodified, as published by the author; its license text and credit stay with the kext. Source: the `2.3.7` tag at `github.com/acidanthera/VoodooPS2`. |
| BlueToolFixup (Bluetooth on macOS 12 and later with a third-party adapter), by acidanthera | The `BlueToolFixup.kext` inside the BrcmPatchRAM `2.7.2` release (`BrcmPatchRAM-2.7.2-RELEASE.zip`) | **GPL-2.0** (`LICENSE` in the repo). Pinned to the exact asset and sha256 (`p1401/components.json`); source: the `2.7.2` tag at `github.com/acidanthera/BrcmPatchRAM`. |
| RealtekBluetoothFirmware (Realtek Bluetooth firmware loader, USB vendor 0BDA), by thegwchr | Carried in the macOS 27 kit (`kit/v3-kit.json`); the author's account no longer exists, so there is no release to pin | **GPL-2.0-or-later** (SPDX header in the source). The copy in the kit is the one that ran on macOS 27.2; its source is the project's repository as it was published. |
| SimpleMtkBtFw (MediaTek Bluetooth), by laobamac | The project's `1.0.0` GitHub release (`SimpleMtkBtFw-1.0.0-RELEASE.zip`) | **GPL-3.0** (`LICENSE` in the repo). Pinned to the exact asset and sha256 `b6afbe45…dc84954`, verified on download. Source for this binary is the tagged release at `github.com/laobamac/SimpleMtkBtFw` (tag `1.0.0`). |
| AirportRTW (Realtek Wi-Fi), by souissiak1-maker | Release `V2.3.3`, the Sequoia or Tahoe build | **GPL-2.0**. Pinned by size and sha256 (`p1401/community.py`); source: the `V2.3.3` tag. Opt-in (experimental drivers). |
| AirportItlwm for Intel BE200/BE201 Wi-Fi 7, by Ersiter | Release `FIX31-20261109`, the Sequoia or Tahoe build | **GPL-2.0**. Pinned by size and sha256 (`p1401/community.py`); fetched from the author's GitHub, never bundled; source: the release tag. Opt-in (experimental drivers). |
| ForbiddenItlwm and BTLEAdvFixup 0.9.9, by retropineaple | Release `v0.7.0-beta.1`, the Sequoia or Tahoe zips | **GPL-2.0**. Pinned by size and sha256 (`p1401/forbidden_itlwm.py`); offered only on a macOS build its author lists, fetched from the author's GitHub on the user's Mac, never mirrored or bundled. |
| IntelBluetoothFirmware (Intel Bluetooth on macOS 26.5 and later), by lshbluesky, and BlueToolFixup, by Ersiter | Releases `v2.5.3` and `2.7.5` | **GPL-3.0** and **GPL-2.0**. Pinned by size and sha256 (`p1401/bluetooth_pins.py`); fetched from the authors' releases, source: the matching tags. |
| AirportMtkWlan (MediaTek Wi-Fi on macOS 26), by flxxxxddd, from laobamac's SimpleMtkWlan | Release `v1.5.0` | **GPL-2.0**. Pinned; source: the `v1.5.0` tag. Opt-in. |
| AirportWCN7850 (Qualcomm WCN7850 Wi-Fi), by razvanccr | Release `v0.0.2` | **GPL-2.0** (OpenBSD `qwz(4)` port, ISC parts; firmware from linux-firmware). Pinned; source: the `v0.0.2` tag. Opt-in, macOS 26. |
| BluetoothWCN7850 (Qualcomm WCN7850 Bluetooth), by razvanccr | Release `v1.0.0` | **MIT**. Pinned. Added for the USB IDs it matches. |
| XhciNudge and KernReserveLow (AMD laptop USB fixes), by MonkaKokosowa | Releases `1.0` | **MIT**. Pinned. Opt-in, for AMD xHCI 1022:161D/161E/15D6/15D7. |
| LegionCbmrFix, LegionI2CArrowLake, LegionITEKbdFix, LegionCpuPower, by watchthelight | Releases `1.0.0`, `1.2.0`, `1.0.0`, `0.3.3` | **BSD-3-Clause** (CbmrFix), **ISC** (the others). Pinned. CbmrFix and CpuPower are opt-in. |
| AMDRadeonRDNA4 (AMD RX 9070 family driver), by Sunneva N. Mariu (RX4Darwin) | Release `0.5.0` (commit `4631042`) of RX4Darwin/AMDRadeonRDNA4.kext | **BSD-3-Clause**. Downloaded from the author's GitHub only, pinned by size and sha256 (`p1401/amd_rdna4.py`, `mac/Resources/nullmoth-setup.sh`); its release carries its licence. Opt-in (experimental drivers) for 1002:7550 and 1002:7551, and 1002:7590 (RX 9060) experimentally: its author tests macOS 15 and 26, not 27. Display, Metal and hardware video (the Metal package is installed by the Mac app). |
| WhateverXe (Intel Xe graphics, Mac app, opt-in), by b00t0x | Release `0.8.7` (commit `9092eb4`) | **BSD-3-Clause**. Pinned by sha256 in `mac/Resources/nullmoth-setup.sh`; only offered for the Intel GPU IDs it supports. |
| WhateverXe Graphics and its uninstall script, by b00t0x | Release `v0.4.6` and commit `85767ab` of WhateverXe-Graphics | Downloaded on the user's Mac from the author's GitHub only, each pinned by sha256. Never mirrored or redistributed by NullMoth: the package holds Apple's Intel graphics drivers as adapted by its author. |
| AMFIAnchor and its injector (loads WhateverXe Graphics' signing anchor with AMFI on), by b00t0x | Release `0.1.2` of b00t0x/AMFIAnchor; the injector is its `Injectors/AMFIAnchorInjector.kext` Info.plist at the same tag | **BSD-3-Clause**. Downloaded on the user's Mac from the author's GitHub only, each pinned by sha256 (`mac/Resources/nullmoth-setup.sh`). |
| YT6801 Ethernet driver (DriverKit), by MiniYv | Release `v1.0.13` | **GPL-2.0**. Named in a build notice for the Motorcomm YT6801 adapter on macOS 26, pinned by size and SHA-256 in `p1401/community_net.py`; downloaded by the user from the author's GitHub only, never hosted, bundled or merged by NullMoth. |
| IntelMKLFixup (Intel MKL compatibility for AMD processors), by carnations-botanica | Release `1.0.0` | **GPL-3.0** (`LICENSE` in the repo). Pinned by size and sha256 (`p1401/community.py`); source: the `1.0.0` tag. Opt-in (experimental drivers), AMD processors only. |
| IntelMKLFixup (Intel MKL compatibility for AMD processors), by carnations-botanica | Release `1.0.0` | **GPL-3.0** (`LICENSE` in the repo). Pinned by size and sha256 (`p1401/community.py`); source: the `1.0.0` tag. Opt-in (experimental drivers), AMD processors only. |

## Pinned components (the list the build checks every download against)

`p1401/components.json` holds one row per component 1401 downloads from its author: release tag, asset, URL, SHA-256, license
and tier. The table below is generated from it (`python3 -m p1401.components`) and a test fails if the two differ.

<!-- components:begin (generated by python3 -m p1401.components; do not edit by hand) -->

| Component | Release | Author | License | How 1401 gets it |
|---|---|---|---|---|
| 9070XT-9060XT-Hackintosh-macOS (4 builds) | v0.1.0-rc6a | ekremx25 | not stated by the project | the author's release, pinned by SHA-256 |
| AMDRadeonRDNA4 | v0.4.0 | RX4Darwin | BSD-3-Clause | the author's release, pinned by SHA-256 |
| AMD_Vanilla-patches | a174cca8 | laobamac | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| AirportBrcmFixup | AirportBrcmFixup-a5f0628 | dortania | BSD-3-Clause | the author's release, pinned by SHA-256 |
| AirportMtkWlan | v1.5.0 | flxxxxddd | GPL-2.0 | the author's release, pinned by SHA-256 |
| AirportWCN7850 | v0.0.2 | razvanccr | GPL-2.0 | the author's release, pinned by SHA-256 |
| AlpsHID | v1.2 | blankmac | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| AmdTscSync | 2.0.0 | naveenkrdy | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| AppleALC | 1.9.9 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| AppleBCMWLANCompanion | v1.1.0 | 0xFireWolf | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| AppleIGB | - | donatengit | no licence stated: fetched from the author, never copied | link only: not fetched from this list |
| AppleIGC | v1.9 | SongXiaoXi | GPL-2.0 | the author's release, pinned by SHA-256 |
| AsusSMC | 1.4.1 | hieplpvip | MIT | the author's release, pinned by SHA-256 |
| Ath10kMac | v0.0.96 | jonasw8 | GPL-3.0 | the author's release, pinned by SHA-256 |
| Ath3kBT | v1.1.0 | zxystd | BSD-3-Clause | the author's release, pinned by SHA-256 |
| AtherosE2200Ethernet | v2.4.0 | Mieze | GPL-2.0 | the author's release, pinned by SHA-256 |
| BigSurface | v6.5 | Xiashangning | GPL-3.0 | the author's release, pinned by SHA-256 |
| BlueToolFixup | 2.7.3 | acidanthera | GPL-2.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| BluetoothWCN7850 | v1.0.0 | razvanccr | MIT | the author's release, pinned by SHA-256 |
| BrcmPatchRAM | 2.7.3 | acidanthera | GPL-2.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| BrightnessKeys | BrightnessKeys-37bdf47 | dortania | BSD-3-Clause | the author's release, pinned by SHA-256 |
| CPUFriend | 1.3.1 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| CpuTopologyRebuild | 2.0.2 | b00t0x | BSD-3-Clause | the author's release, pinned by SHA-256 |
| CpuTscSync | CpuTscSync-17db149 | dortania | BSD-3-Clause | the author's release, pinned by SHA-256 |
| CryptexFixup | 1.0.6 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| CtlnaAHCIPort | - | lzhoang2801 | not stated by the project | link only: not fetched from this list |
| ECEnabler | 1.0.6 | 1Revenger1 | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| FeatureUnlock | FeatureUnlock-201bd45 | dortania | BSD-3-Clause | the author's release, pinned by SHA-256 |
| Feixiao | v1.0.1 | thegwchr | GPL-2.0 OR BSD-3-Clause | the author's release, pinned by SHA-256 |
| Hackintool | 5.0.11 | benbaker76 | MIT | the author's release, pinned by SHA-256 |
| HibernationFixup | 1.5.5 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| HoRNDIS | rel9.3_2 | TomHeaven | GPL | the author's release, pinned by SHA-256 |
| IntelBluetoothFirmware | 2.5.0 | OpenIntelWireless | GPL-3.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| IntelLucy | v1.1.5 | Mieze | GPL-2.0 | the author's release, pinned by SHA-256 |
| IntelMausi | 1.0.9 | acidanthera | GPL-2.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| IntelMausiEthernet | 3.0.3 | CloverHackyColor | GPL-2.0 | the author's release, pinned by SHA-256 |
| IntelMausiEthernet | v3.0.1 | Mieze | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| KernReserveLow | 1.0 | MonkaKokosowa | MIT | the author's release, pinned by SHA-256 |
| LegionCbmrFix | 1.0.0 | watchthelight-labs | BSD-3-Clause | the author's release, pinned by SHA-256 |
| LegionCpuPower | 0.3.3 | watchthelight-labs | ISC | the author's release, pinned by SHA-256 |
| LegionITEKbdFix | 1.0.0 | watchthelight-labs | ISC | the author's release, pinned by SHA-256 |
| Lilu | 1.7.3 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| Lilu | Lilu-0515f40 | dortania | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| LucyRTL8125Ethernet | v.1.2.3 | Mieze | GPL-2.0 | the author's release, pinned by SHA-256 |
| LucyRTL8125Ethernet | v1.2.4 | Mieze | GPL-2.0 | the author's release, pinned by SHA-256 |
| MediaTek MT7921 RAM code (linux-firmware) | 20261124 | MediaTek (published in linux-firmware) | LicenseRef-LICENCE.mediatek | the author's release, pinned by SHA-256 |
| MediaTek MT7921 ROM patch (linux-firmware) | 20261124 | MediaTek (published in linux-firmware) | LicenseRef-LICENCE.mediatek | the author's release, pinned by SHA-256 |
| MediaTek MT7922 RAM code (linux-firmware) | 20261124 | MediaTek (published in linux-firmware) | LicenseRef-LICENCE.mediatek | the author's release, pinned by SHA-256 |
| MediaTek MT7922 ROM patch (linux-firmware) | 20261124 | MediaTek (published in linux-firmware) | LicenseRef-LICENCE.mediatek | the author's release, pinned by SHA-256 |
| MediaTek MT7925 RAM code (linux-firmware) | 20261124 | MediaTek (published in linux-firmware) | LicenseRef-LICENCE.mediatek | the author's release, pinned by SHA-256 |
| MediaTek MT7925 ROM patch (linux-firmware) | 20261124 | MediaTek (published in linux-firmware) | LicenseRef-LICENCE.mediatek | the author's release, pinned by SHA-256 |
| NVMeFix | 1.1.4 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| NoTouchID | NoTouchID-9010c9e | dortania | Apache-2.0 | the author's release, pinned by SHA-256 |
| NullEthernet | - | RehabMan | not stated by the project | link only: not fetched from this list |
| OpenCorePkg | 1.0.9 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| OpenCorePkg | OpenCorePkg-6d8490d | dortania | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| OpenCorePkg-DEBUG | 1.0.9 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| PC711Probe | v1.8.1 | hrx114514x | PolyForm-Noncommercial-1.0.0 | the author's release, pinned by SHA-256 |
| PC711ProbeForce | v1.8.1 | hrx114514x | PolyForm-Noncommercial-1.0.0 | the author's release, pinned by SHA-256 |
| RTCMemoryFixup | RTCMemoryFixup-4f1db4e | dortania | BSD-3-Clause | the author's release, pinned by SHA-256 |
| RTL812xLucy | v1.1.1 | Mieze | GPL-2.0 | the author's release, pinned by SHA-256 |
| RealtekBluetoothFirmware | - | thegwchr | GPL-2.0-or-later | link only: not fetched from this list |
| RealtekBluetoothFirmware | v1.0.2 | thegwchr | GPL-2.0-or-later | the author's release, pinned by SHA-256 |
| RealtekCardReader | v0.9.7 | 0xFireWolf | BSD-3-Clause | the author's release, pinned by SHA-256 |
| RealtekCardReaderFriend | v1.0.4 | 0xFireWolf | BSD-3-Clause | the author's release, pinned by SHA-256 |
| RealtekRTL8100 | - | Mieze | no licence stated: fetched from the author, never copied | link only: not fetched from this list |
| RealtekRTL8111 | 2.4.2 | Mieze | GPL-2.0 | the author's release, pinned by SHA-256 |
| RealtekRTL8111 | v3.0.0 | Mieze | GPL-2.0 | the author's release, pinned by SHA-256 |
| RestrictEvents | 1.1.7 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| SATA-unsupported | - | lzhoang2801 | not stated by the project | link only: not fetched from this list |
| SimpleMtkBtFw | 1.0.0 | laobamac | GPL-3.0 | the author's release, pinned by SHA-256 |
| Sinetek-rtsx | Releases/v9.0 | cholonam | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| SmallTree-I211-AT-patch | 1.3.0 | khronokernel | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| USBToolBox | 1.2.0 | USBToolBox | no licence stated: fetched from the author, never copied | the author's release, pinned by SHA-256 |
| VirtualSMC | 1.3.9 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| VoodooHDA | Release368 | CloverHackyColor | BSD-2-Clause | the author's release, pinned by SHA-256 |
| VoodooI2C | 2.9.1 | VoodooI2C | GPL-3.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| VoodooI2C | VoodooI2C-5c0c99c | dortania | GPL-3.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| VoodooInput | 1.1.7 | acidanthera | GPL-2.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| VoodooPS2 | 2.3.8 | acidanthera | APSL-2.0 | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| VoodooRMI | 1.4.3 | VoodooSMBus | GPL-2.0 | the author's release, pinned by SHA-256 |
| VoodooSMBus | VoodooSMBus-8fff9b9 | dortania | GPL-2.0 | the author's release, pinned by SHA-256 |
| VoodooTSCSync | - | RehabMan | GPL-2.0 | link only: not fetched from this list |
| WhateverGreen | 1.7.2 | acidanthera | BSD-3-Clause | Dortania's build of the author's tagged commit, pinned by SHA-256 |
| WhateverXe | 0.8.6 | b00t0x | BSD-3-Clause | the author's release, pinned by SHA-256 |
| XHCI-unsupported | v0.8.0 | daliansky | GPL-2.0 | the author's release, pinned by SHA-256 |
| XhciNudge | 1.0 | MonkaKokosowa | MIT | the author's release, pinned by SHA-256 |
| YogaSMC | 1.5.3 | zhen-zen | GPL-2.0 | the author's release, pinned by SHA-256 |
| acpica | R2024_12_12 | acpica | BSD-3-Clause OR GPL-2.0 | the author's release, pinned by SHA-256 |
| amd-rdna4-macos | v0.1.0-49f7f20c | nullmoth | per package (SimpleMtkWlan GPL-2.0 with source, AMDRadeonRDNA4 BSD-3-Clause, VirtualSMC set BSD-3-Clause, NullMoth's own EFI drivers PolyForm Noncommercial) | the author's release, pinned by SHA-256 |
| iBridged | 1.0.1 | Carnations-Botanica | BSD-3-Clause | the author's release, pinned by SHA-256 |
| itlwm (9 builds) | v2.3.0 | DexterSLamb | GPL-2.0 | the author's release, pinned by SHA-256 |
| itlwm (6 builds) | v2.3.0 | OpenIntelWireless | GPL-2.0 | the author's release, pinned by SHA-256 |

<!-- components:end -->

## Apple software

Liberator never ships Apple software. Parts that must come from Apple are read from your own Mac (an Apple-sealed older
macOS volume, or your own Tahoe) or downloaded from Apple's servers onto it. Patch packages that rehost Apple's binaries
(for example PatcherSupportPkg and MetallibSupportPkg) are never fetched or bundled.

## Community graphics projects read for NullMoth's own drivers

Nothing in this table is downloaded or shipped by 1401. NullMoth's own drivers use the idea, and where code is reused it
keeps the author's notice and licence. The full list (32 projects, licence and verdict for each, pinned commits) is
`docs/COMMUNITY-DRIVERS.md`.

| Project | License | What NullMoth takes |
|---|---|---|
| PrimeBridge, by myvoow (https://github.com/myvoow/PrimeBridge) | MIT, Copyright (c) 2026 myvoow. Its author allowed NullMoth to use and link it (stated to the NullMoth maintainers, November 2026) | The method of showing an NVIDIA-rendered desktop on the internal screen of a laptop whose panel belongs to an AMD integrated GPU: copy each frame into the firmware framebuffer, and write straight into it once the iGPU's memory window has been verified. Any code taken from `PrimeBridge-source/` keeps the MIT notice above. Its `NVRMFB-patch/` is NullMoth's own PolyForm code and is not reused. |
| Hackintosh-XPS13Plus-IrisXe-Tahoe, by JulioNectar | Thou Shalt Not Profit License 1.0 | Not included and not hosted. For a Dell XPS 13 Plus the build notice gives the author's archive of one commit, pinned by SHA-256, for the user to fetch from the author's GitHub. |
| WTLIntelGfx (XeGfx), by watchthelight | BSD-2-Clause for the shim, tools and docs; the parts forked from NullMoth stay PolyForm Noncommercial | Reviewed patches for the AMD / Intel test driver (Meteor Lake and Arrow Lake bring-up). |
| nullarc by luuumi-dev, ArrowWhatever by Mountainatic, IrisXe-macos-driver by zep245, vibe-nullmoth-xe3-qemu by ericek111, Meteor-Lake-Xe-LPG-Metal-Graphics by VedCloud, RedNavi by Helemen7 | Per project (`docs/COMMUNITY-DRIVERS.md`) | Read for findings on Radeon 780M, Arrow Lake, Tiger Lake, Panther Lake and Navi 32 bring-up. A patch is merged only where its licence allows it and the author is credited in the commit. |

### Written again in NullMoth's own code

Where a community project showed what a machine needs, 1401 carries its own implementation, with its own tests. Nothing
below was copied; the project is named as the source of the finding.

| Project | What it showed | Where it is in 1401 |
|---|---|---|
| Hackintosh-XPS13Plus-IrisXe-Tahoe, by JulioNectar | A 4 performance + 8 efficiency core Raptor Lake-P laptop freezes right after EXITBS with the efficiency cores on, because the kernel divides the logical-processor count by a core count that is 128 under ProvideCurrentCpuInfo; CPUID leaf 1 reporting 128 fixes it | `p1401/machine_recipes.json` and `policy.py` (`set_cpuid1_logical_per_package`), `tests/test_machine_recipes.py` |
| AMDHelper, by LuneFlu | A Ryzen laptop is helped by a power-limit profile applied at start and refreshed | `mac/Resources/nullmoth-ryzen-power.sh`, `tests/test_ryzen_power.py`. The profile calls RyzenAdj (FlyGoat/RyzenAdj, LGPL-3.0), tag v0.19.0, commit ea71739b4a3e1a0a624dfd1c9c268a31cb2a4182. Upstream has no macOS port, so NullMoth wrote the OS layer (`mac/Resources/ryzenadj-macos/osdep_macos.c`, LGPL-3.0, combined with the unmodified tag; this folder plus the tag is the complete source) and the NMSMN kext it talks to (driver tree, opt-in with nmsmn=1). The pinned build's SHA-256 is in `mac/Resources/ryzenadj.sha256`: a97c6b71fc18cbc83d942b1f16257790c34a7c54d25ae507bbaaa0780b29d87b (signed ad hoc with the entitlement com.nullmoth.ryzenadj, which the kext requires of its caller; the kext lets only a root process named ryzenadj with that entitlement connect, allows only the SMU mailbox registers, and runs the power-table exchange with the SMU itself and reads the table only inside firmware-reserved memory) |
| AMD_Vanilla, by AMD-OSX | The kernel patches AMD processors need | The build already uses the maintained fork's list, which covers it; `tools/check/compare_amd_kernel_patches.py` shows that (two of its patches are stale for macOS 26) |

### The download mirror

`nullmothsystems.com/mirror` keeps byte-identical copies for networks that cannot reach GitHub (`p1401/mirror.py`). It
holds only what each project's licence lets NullMoth redistribute (`p1401/licenses.json`, checked by
`tests/test_licenses.py`): permissive projects as published, copyleft projects with the source of that exact commit or
tag beside the binary. Projects with no licence, a restrictive licence, or files that come from inside another tool
(OpenCore Legacy Patcher's payloads, the engine author's file host) are never copied there; the engine downloads those
from their authors as before.

## The Python runtime in the Windows package

Pinned by URL and SHA-256 in `windows/release-inputs.json`, installed by `tools/build/windows_release.py`, unmodified.

| What | From | License |
|---|---|---|
| CPython 3.13.17 (Windows embeddable package) | python.org | PSF License 2.0 (`LICENSE.txt` in the runtime folder) |
| pywin32 312 | PyPI | PSF License |
| WMI 1.5.1, by Tim Golden | PyPI | MIT |
| certifi 2026.10.23 (Mozilla's CA list) | PyPI | MPL-2.0 |

## Built and redistributed by 1401 (with source), verified by hash

| What | Upstream | License and source |
|---|---|---|
| SimpleMtkWlan (MediaTek Wi-Fi) kext, by laobamac | `github.com/laobamac/SimpleMtkWlan` at commit `37ba676`, built by 1401 against acidanthera/MacKernelSDK (BSD-3) at commit `3f75008` with the macOS 15 SDK (`tools/build/build_mtkwlan.sh`) | **GPL-2.0** (`LICENSE` in the repo). 1401 distributes the built kext because the project ships no release, so it also hosts the exact matching source: the kext is `nullmothsystems.com/mirror/da0ef982…ee18f9` (sha256) and its GPL-2.0 source is `nullmothsystems.com/mirror/3109381a…cd49fa` (sha256), both pinned in `p1401/mirror.json` and `p1401/netsupport.py` and verified on download. MacKernelSDK is BSD-3 and keeps its own notice. |
| `NullMothMCEOff.kext` (turns Apple's machine-check reporter off on AMD and Mac Pro class machines) | Written by NullMoth (`p1401/own_mce.py`); it holds an Info.plist and no code. Its behaviour is the same as AppleMCEReporterDisabler by XLNC, which has no license and is not copied | PolyForm Noncommercial 1.0.0, NullMoth's own. |
| `acpidump.exe` (ACPICA R2024_12_12) | Intel ACPICA GitHub release | sha256 pinned in `p1401/scan.py`. ACPICA is dual BSD-3 / GPL-2. |
| macOS recovery image | **Apple**, from `osrecovery.apple.com` to the user's own USB stick | Apple's RSA-signed chunklist, with every chunk hash-checked as it streams |

## The NullMoth brand is not licensed

The license covers 1401's software and nothing else. The names **NullMoth** and **NullMoth Systems** and the moth logo
(`p1401/moth-mark.jpg`) are © 2026 NullMoth Systems, all rights reserved; no trademark rights are granted.

- Unmodified copies of 1401 may carry them exactly as shipped.
- A modified version must drop them: replace or delete `p1401/moth-mark.jpg` (or render with `mark=b""`), take the
  NullMoth names off the pages it generates, and never present itself as NullMoth's.

## Carried in the macOS 27 kit: the RDNA4 driver for Radeon RX 9000 cards

The kit's `driver_rdna4` package carries the files of two community releases (0.1.3 and 0.1.4) as published, with its own
licence files beside it (`driver_rdna4/LICENSES`, including its list of third-party parts). One thing is not as
published: the Metal driver bundle is release 0.1.3's, holding release 0.1.4's macOS 27 executable, and is sealed again
with an ad hoc signature. The start-up driver `Navi48Bringup27.kext` is release 0.1.4's as published. The bundled Python
is carried without its links, which the installer makes again. NullMoth wrote the installer around the driver, not the driver.

| Part | From | License |
|---|---|---|
| Kernel drivers (Navi48Bringup27, RDNA4FB, Navi48Accel), Metal driver, video decoder plug-in, translate service | The RDNA4 macOS driver contributors: github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS (0.1.3) and github.com/ekremx25/9070XT-Hackintosh-macOS27 (0.1.4) | MIT; RDNA4FB is BSD-3-Clause (Sunneva N. Mariu) |
| Mesa RADV inside the Metal driver | The Mesa authors | MIT and Mesa's per-file licences |
| Shader translator (`libn48xlate.dylib`) | metal2vulkan (Anees Iqbal, github.com/steelbrain/metal2vulkan), with NullMoth's and that project's changes. Source: the repositories named in the first row, at releases 0.1.3 and 0.1.4. | LGPL-3.0-or-later. The library is a separate file in the Metal bundle (`Contents/Resources/libn48xlate.dylib`), so a build of your own can replace it; the bundle then needs sealing again (`codesign --force --sign -`). The licence texts are in `driver_rdna4/LICENSES`. |
| AMD GPU firmware inside Navi48Bringup27 | AMD, from linux-firmware | AMD's redistributable firmware licence (`LICENSE.amdgpu`: binary form only, no reverse engineering, notice kept). Its text is in `driver_rdna4/LICENSES`. |
| Python runtime (CPython 3.12.16), spirv-val | python-build-standalone; Khronos SPIRV-Tools | PSF License 2.0; Apache-2.0 |

## Carried in the macOS 27 kit: the ArcXe driver for Intel Arc A-series cards

The kit's `driver_arcxe` package carries the ArcXe release unmodified, with its own licence and notice files beside it
(`driver_arcxe/LICENSES`). NullMoth wrote the installer around it, not the driver.

| Part | From | License |
|---|---|---|
| Kernel drivers (ArcXe 0.30.0, ArcXeFB 0.11.0), Metal driver (0.13.0) | The ArcXe contributors: github.com/ctytech/arcxe, release v0.30.0; the kernel driver follows Linux's xe and i915 drivers (Intel, MIT) | MIT |
| Mesa ANV inside the Metal driver | The Mesa authors, tag mesa-26.3.0-rc3, with the ArcXe patch `anv/anv-macos.patch` | MIT and Mesa's per-file licences (`LICENSES/Mesa-license.rst`) |
| Shader translator (`libnvmtl_translate.dylib`) inside the Metal driver | metal2vulkan (Anees Iqbal, github.com/steelbrain/metal2vulkan), with NullMoth's and ArcXe's changes. Source: the `translator/` folder of github.com/ctytech/arcxe at tag v0.30.0, a copy of `translator/` of github.com/nullmoth/nvidia-macos-driver at commit 7412cdde81447f78da0ebb64216dc258d8beaedb with the changes marked in the source | LGPL-3.0-or-later. The library is a separate file in the Metal bundle (`Contents/Resources/libnvmtl_translate.dylib`), so a build of your own can replace it; the bundle then needs sealing again (`codesign --force --sign -`). The texts are `LICENSES/translator-LGPL-3.0.txt` and `translator-GPL-3.0.txt`. |
| FFmpeg 8.0 (libavcodec, libavutil) inside the video bundle (carried switched off) | The FFmpeg authors, https://ffmpeg.org/releases/ffmpeg-8.0.tar.xz, unchanged | LGPL-2.1-or-later. Linked statically into `ArcXeVideo.bundle/Contents/MacOS/ArcXeVideo`; the bundle's licence folder lists the configuration it was built with. The bundle's own source (`video/` and `build/build_vt.sh` of github.com/ctytech/arcxe at tag v0.30.0, MIT) builds it again with another copy of the two libraries. |
| Rust crates compiled into the translator | Their authors | MIT, Apache-2.0, Unicode-3.0 and Unlicense; the texts are in the Metal bundle's `Contents/Resources/licenses` |
| Intel Media Driver (AV1 encoder rate control was written from it; no code of it is included) | Intel, github.com/intel/media-driver, commit f9d95d50 | MIT (`LICENSES/intel-media-driver-LICENSE.md`) |
| GuC firmware `dg2_guc_70.bin` (GuC 70.53.0), carried unmodified | Intel, from linux-firmware tag 20261019 | Intel's redistributable firmware licence (`LICENSE.i915`: binary form without modification, no reverse engineering, notice kept). Its text is `LICENSES/Intel-firmware-LICENSE.i915.txt`. |

## Apple

1401 contains no Apple software and serves none. macOS downloads from Apple's servers directly onto the user's own
machine. 1401 ships no decryption keys and circumvents no Apple access control. The macOS license terms are
between the user and Apple, and 1401's README says so plainly.

## Source added with Beta 12 (`source/`)

| Where | What it stands on | Licence |
|---|---|---|
| `source/wifi/` | Realtek's rtw89 driver from Linux (`source/wifi/Linux/`), FreeBSD's LinuxKPI | each file's own header; the list is in `source/wifi/NOTICE.md` |
| `source/wifi/Firmware/` | Realtek firmware files, unchanged | Realtek's redistribution licence, as in linux-firmware |
| `source/graphics-test/` | Linux DRM drivers through FreeBSD's drm-kmod and LinuxKPI, Mesa, libdrm, fetched at pinned revisions by its scripts | the list, with every author and commit read, is in `source/graphics-test/THIRD_PARTY.md` and `source/graphics-test/licenses/` |
| `source/nvidia/` | NVIDIA's open kernel modules, Mesa (NVK), LLVM and the other projects named in `source/nvidia/NOTICE`, fetched at pinned revisions by its build scripts | each as listed in `source/nvidia/NOTICE` and `source/nvidia/licenses/` |
| `source/platform-kexts/`, `source/ioapic/`, `source/loader/`, `source/helpers/` | NullMoth's own | this repository's licence |
