# What is in this tree

Liberator is one app for PCs and Macs. It reads the hardware it runs on and builds the matching macOS 27 setup
(Golden Gate). Everything it installs is built from this tree, or downloaded from Apple and NVIDIA on the user's own
machine; no Apple or NVIDIA file is part of it.

| folder | what it is |
|---|---|
| `mac/` | the macOS app, its setup scripts (`Resources/nullmoth-setup.sh`, `Resources/nullmoth-golden-gate.sh`) and tests |
| `kit/` | the macOS 27 kit's installers: lay-down and kernel-collection scripts, the driver, built-in-graphics and Mac Pro packages, the system package and its start-up helpers. `kit/v3-kit.json` is the kit's manifest |
| `source/interp` | the interpreter that runs macOS 27's Apple-silicon programs on Intel |
| `source/translator` | the ahead-of-time translator the interpreter's tables are built from |
| `source/sandbox` | the Sandbox policy for macOS 27 on Intel (macOS 27 ships none for Intel) |
| `stock27/` | stock macOS 27 support: the exec-hook kernel extension source (`hook/`, built with its own `Makefile`, with an in-source `-DA2X_SELFTEST` harness), the keepalive start-up script, and the system-volume update payload. See `stock27/README.md` |
| `realmac27/` | real Mac support (Mac Pro, Late 2013): the platform driver used on PCs and Macs, the HD Audio driver, the AMD shader-compiler hook and helper tools. See `realmac27/README.md` |
| `upstream/` | third-party projects used as they are, each under its own licence |

The kernel collections are rebuilt on the user's machine from Apple's Kernel Debug Kit for macOS 27.2 (26B123) and
the patch files in the kit. The AMD graphics drivers on a Mac Pro are copied from that Mac's own macOS Tahoe.

# Every program in the macOS 27 kit and where its source is

The kit is `nullmoth-v3-kit-3.0.0-beta.12.tar.gz`. "Proven" means the source's own build has the same build identifier
(LC_UUID) as the program in the kit, or compiles to the same instructions. "Text match" means every sentence the program
prints is in the source. "Newest tree" means the tree the program came from, at its newest commit, not yet matched to
the shipped build.

## In this repository

| In the kit | Source | How it was matched |
|---|---|---|
| `system/a2x/a2xhost-cat`, `a2xhost-*.unsigned`, `a2xpre.dylib` | `source/interp/` (built by `mkhost.sh`, `mkhost-mac3.sh`, `mkpre.sh`), tables from `source/translator/` | built from this tree |
| `system/a2x/a2xlaunch` | `source/interp/a2xdispatch.c` (`mkdispatch.sh`) | text match |
| `system/a2x/guestset` | `source/guestlib/guestset.c` | built from this tree |
| `system/a2x/unroute` | `kit/system/unroute.c` | built from this tree |
| `system/a2x/a2xroute`, `a2xshim` | `source/helpers/a2xroute.c`, `a2xshim.c` | text match |
| `system/a2x/libcsfill.dylib` | `source/helpers/csfill/` | text match |
| `system/a2x/a2xresp` | `source/helpers/rewritten/a2xresp.c` | written again from the shipped program; same instructions |
| `system/bringup/nvgo` | `source/helpers/rewritten/nvgo.c` | written again from the shipped program; same instructions |
| `system/bringup/wsready` | `source/helpers/wsready.c` | text match |
| `system/lib/charging-init.dylib` | `source/helpers/charging-init.m` | text match |
| `system/menubar/NullMoth Menu Bar` | `source/helpers/menubar-guard.swift` | text match |
| `Kexts/a2x_exec_hook.kext` | `stock27/hook/` | built from this tree |
| `Kexts/A2XACPIPlatform.kext`, `A2XCPUPM.kext`, `NMXRTC.kext` | `realmac27/kext/` | built from this tree |
| `Kexts/efiruntime.kext`, `efinvram.kext`, `smbios.kext` | `source/platform-kexts/` | proven (build identifier). `efinvram` is then changed by `efinvram/nvdict.py` |
| `Kexts/NetArm2x86IOAPIC.kext` | `source/ioapic/` | proven (build identifier) |
| `Kexts/NativeUSBHIDRoute.kext` | no program: its `Info.plist` in the kit is all of it | |
| `driver/payload/Library/NullMoth/bringup/auxkcload` | `source/loader/auxkcload/` | text match (all 135 sentences) |
| `driver/payload/Library/Extensions/NMXAudio.kext` (also in `driver_apple`) | `realmac27/audio/NMXAudio/` | built from this tree |
| `driver/payload/Library/Extensions/RTW89Wifi.kext` | `source/wifi/Kexts/RTW89Wifi/` (`build.sh`) | built from this tree. Before the kept-key change of Beta 12, this source compiled to the same instructions as the extension Beta 11 shipped |
| `driver/payload/Library/Extensions/RTW89Bridge.kext` | `source/wifi/Kexts/RTW89Bridge/` | text match (16 of 16). The shipped build is from before the last change to this folder (BAR 0 behind a per-personality key), which is in the source and not in the kit |
| `driver/payload/Library/NullMoth/wifi/rtw89d` | `source/wifi/Daemon/`; Realtek's Linux driver it stands on is in `source/wifi/Linux/` | newest tree. The shipped daemon was built from this tree as it stood before the compatibility work for other chips (MediaTek, Intel, Atheros) was added; that later work is in the source and not in the kit |
| `driver/payload/Library/NullMoth/wifi/rtwdbg` | `source/wifi/rtwdbg.c` | text match |
| `driver/payload/Library/NullMoth/wifi/loadkc.bin` | `source/helpers/rewritten/loadkc.c` | written again from the shipped program; same instructions |
| `driver_test/payload/Library/Extensions/NMXGPU.kext` | `source/graphics-test/xkpi/` over the Linux and FreeBSD trees its scripts fetch at pinned revisions, with `liberator-igpu27-patches/nmx-display-pipe.patch`, then `liberator-igpu27-tools/patch_nmxgpu_darwin27.py` on the built kext | proven (build identifier) against the build made that way. The tree here is newer than that build by later commits |
| `driver_test/payload/Library/GPUBundles/nvmtl/libvulkan_intel.dylib`, `libvulkan_radeon.dylib`, `libdrm*.dylib` | Mesa and libdrm at the revisions pinned in `source/graphics-test/tools/release_userland.sh`, with `patches/mesa-macos.patch` and `patches/libdrm-macos.patch` | built by that script |
| `driver_apple/payload/usr/local/lib/nullmoth/amd_onequeue.dylib`, `amdil_rtfix.dylib`, `rbdest.dylib` | `realmac27/gpu/` | built from this tree |
| `driver_apple/payload/usr/local/libexec/nullmoth/audsel` | `realmac27/tools/audsel.c` | built from this tree |
| `driver_apple/ggmacho`, `nmwifirename`, `laydown/nmdsc` | `native/` | built from this tree |
| `laydown/apfsgroup`, `cache4k` | `kit/laydown/apfsgroup.c`, `cache4k.c` | built from this tree |
| every script, launch job and manifest | `kit/` | the kit's own files |

## The NVIDIA driver for macOS 27 (`source/nvidia/`)

Liberator carries its own copy of the NVIDIA driver, built for macOS 27. It is a separate line from the driver for macOS 15
and 26 in github.com/nullmoth/nvidia-macos-driver, which it grew from.

| In the kit | Source | How it was matched |
|---|---|---|
| `Kexts/NVRM.kext` | `source/nvidia/kexts/NVRM/`, over NVIDIA's open kernel modules fetched by `source/nvidia/build/build_nvrm.sh` | the copy that built the kit's extension differs from this tree in comments only (checked token by token) |
| `driver/payload/Library/Extensions/NVRMFB.kext` | `source/nvidia/kexts/NVRMFB/` | the build copy's main source file is this tree's, byte for byte |
| `driver/payload/Library/Extensions/NVAccel.kext` | `source/nvidia/kexts/NVRM/accel/` | carried over from the Beta 11 kit: built from an earlier state of this tree |
| `driver/payload/Library/Extensions/NVRMAGDC.kext`, `driver/legacy/NVRMLegacy.kext` | `source/nvidia/kexts/NVRMAGDC/`, `source/nvidia/kexts/NVRMLegacy/` | carried over from the Beta 11 kit: built from an earlier state of this tree |
| `driver/payload/Library/GPUBundles/NVMTLDriver.bundle` | `source/nvidia/plugin/` (`build/build_plugin_27.sh`) and `source/nvidia/translator/` | carried over from the Beta 11 kit: built from an earlier state of this tree |
| `driver/payload/Library/GPUBundles/nvmtl/libvulkan_nouveau.dylib` | `source/nvidia/nvk/`: patches on Mesa at `nvk/MESA_BASE` | carried over from the Beta 11 kit: built from an earlier state of this tree |
| `driver_test/payload/Library/Extensions/NMXAccel.kext` | `source/nvidia/kexts/NVRM/accel/` built for the test driver, with `source/graphics-test/liberator-igpu27-patches/driver-v3-nmxaccel-display-pipe.patch` | proven (build identifier) against the build made that way |

The comments of this tree were made plain before publishing: the code is unchanged, checked token by token for every C,
C++ and Objective-C file touched and line by line for the Rust ones. Four download commands in its build and package
scripts gained a time limit.

## Other people's work, carried as they ship it

`Kexts/Lilu.kext` and `BlueToolFixup.kext` (Acidanthera), `RealtekBluetoothFirmware.kext`, `system/a2x/libc++.1.0.dylib`
(LLVM 22.1.8), `driver/payload/Library/GPUBundles/nvmtl/libvulkan.1.4.362.dylib` (the Khronos Vulkan loader), the
Intel Arc package in `driver_arcxe/` (ArcXe, MIT), the Radeon RX 9000 package in `driver_rdna4/` and
`Kexts/Navi48Bringup27.kext` (MIT; the package also carries its own Python), and Realtek's firmware files. Their
licences are in `NOTICE.md` and beside each tree.

`source/wifi/Makefile` still names two parts that are not in the kit and not in this tree (an Ethernet-style extension and a small network tool); the Wi-Fi extension the kit ships is built by `source/wifi/Kexts/RTW89Wifi/build.sh`.

`driver/payload/Library/KernelCollections/AuxiliaryKernelExtensions.kc` is not a program of its own: it is the kernel
extensions above linked into one file.
