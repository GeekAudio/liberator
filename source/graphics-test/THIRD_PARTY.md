# Third-party work in the AMD RDNA support

Licence scope: `LICENSE` (PolyForm Noncommercial 1.0.0) covers NullMoth's own code in this repository. Files and
directories that say otherwise keep their own terms: the forked upstream sources keep their headers (amdgpu: MIT;
LinuxKPI/FreeBSD: BSD), and NMXNPU (`xkpi/kext-npu`) is GPL-2.0 with its own notice. The code ported into the safe-attach
files is used under the MIT licences reproduced below, which ship with the package (`Library/NullMoth/licenses`).

The AMD driver in `xkpi/` is upstream amdgpu (drm-kmod) run through LinuxKPI; its sources keep their own licence
headers. This file covers what the RDNA 4 safe-attach work (`xkpi/override/amd/nmx_amdgpu_safe*`, the forks
`fork_amdgpu.py` makes, and `tools/rdna4-sim`) takes from other projects, and what was only read.

## Used (permissive licences; notices below)

| Project | Licence | What is used | Where |
|---|---|---|---|
| Linux amdgpu, via drm-kmod (AMD) | MIT (each file's header) | `amdgpu_device.c`, `amdgpu_psp.c`, `smu_cmn.c`, `gmc_v6_0.c`-`gmc_v9_0.c` forked with anchored edits; the GCN 1-3 and GC 9 APU firmware rules (`gfx_v6..v9_0`, `gmc_v6..v8_0`, `cik_sdma`, `sdma_v2_4/v3_0`, `si_dpm`, `amdgpu_cgs`, `psp_v10/v12_0`, `amdgpu_ucode` legacy naming); the semantics of `psp_wait_for`, `__smu_cmn_poll_stat`, `soc24_need_reset_on_init`, `psp_v14_0_is_sos_alive`; the IP block order; the PSP v14 mailbox protocol and bootloader commands; firmware names (`MODULE_FIRMWARE`); IP versions (`amdgpu_discovery.c`) | `override/amd/*`, `tools/rdna4-sim/sim.c` (a model of the sequences, not a copy) |
| Cobalt64 (github.com/Almosst-DEV/Cobalt64, commit d1f7bad) | MIT | The read-only preflight before any write (PSP C2PMSG_35/81 and MMHUB FB_LOCATION), the bring-up ladder as stages that each gate the next, the register indices it cross-checked, keeping SMU teardown away from a live firmware display | `nmx_amdgpu_safe.c` (`nmx_safe_preflight`, the stage ladder), `nmx_amdgpu_safe_glue.c` (`w_hw_fini`) |
| tinygrad AM driver (github.com/tinygrad/tinygrad, commit 688add1) | MIT | The boot states a card can be in when a driver starts (not initialised, initialised by another driver, initialised by itself) | `nmx_amdgpu_safe.h` (`enum nmx_boot_state`) |
| libdrm `data/amdgpu.ids` | MIT | RDNA 4/3/2 PCI device and revision IDs and marketing names | `nmx_amdgpu_safe.c` chip table, test arm `ids_resolve` |
| Mesa `src/amd/common/amdgpu_devices.c` (IDs) | MIT | APU device IDs and gfx targets (Phoenix, Strix Point, Rembrandt, Raphael, Mendocino, Van Gogh) | `nmx_amdgpu_safe.c` chip table |
| Mesa `src/amd/common/amdgpu_devices.c` | MIT | The gfx1201 drm-shim entry, copied with Navi 44 values into a synthetic gfx1200 entry at test time (not committed) | `tools/rdna4-sim/add_gfx1200_shim.py` |

## Community work reviewed for this release

Each entry: author, repository, commit read, licence, and what was done with it. Code the authors mark as written with an AI
assistant is read for the idea only and reimplemented here; nothing below was copied from such a commit.

| Author and repository | Commit | Licence | Used |
|---|---|---|---|
| watchthelight, watchthelight-labs/WTLIntelGfx (Meteor/Arrow Lake i915 and XeGfx on a fork of this tree) | aac09a4 | BSD-2-Clause | Two small i915 fixes found in its overlay (`xkpi/src/i915`): the next-signaler read in `signal_irq_work` and the `xchg` of the heartbeat's pending request. Reimplemented as `xkpi/patches/drm-kmod-i915-races.patch` against drm-kmod's own files (MIT). Its `linux_schedule.c` wake fix is already in `override/src/linux_schedule.c` |
| Wentao Liang, Linux patch "drm/i915/gt: Fix ce use-after-free in signal_irq_work()" (2026-09-16) | n/a | MIT (the file's licence) | The change in `intel_breadcrumbs.c`, written for LinuxKPI's RCU list macros |
| Ved Prajapati, VedCloud/Meteor-Lake-Xe-LPG-Metal-Graphics | 62de794b8a | custom, all rights reserved | Not used. The bug reports it first made (the breadcrumb use-after-free on Meteor Lake, the lost-wakeup in `schedule_timeout`) are facts about Linux code and are credited here as the finder |
| Mountainatic, Mountainatic/ArrowWhatever (patches over XeGfx for Arrow Lake-HX: GGTT zero-copy scan-out, Tile4/CCS scan-out, 240 Hz HiDPI, colour) | 555fbb2f3c | PolyForm-Noncommercial-1.0.0 and MIT | Read. The patches are binary-level changes to the XeGfx family of kexts, which NMXGPU does not use. Three ideas reimplemented in our own code against i915 and the DRM core: raising the GPU's minimum clock when frames come late (`nmx_freq_floor.h`, `override/i915/nmx_i915_floor.c`), Tile4/CCS modifier selection for a scan-out buffer (`nmx_scanout_modifier.h`, selection only), and HiDPI modes scaled by the primary plane (`nmx_modes_add_hidpi`, `scale_primary`). Nothing copied |
| prasadxev-stack, zep245/IrisXe-macos-driver (a fork of this tree for Tiger Lake) | c71dffcdfc | PolyForm-Noncommercial-1.0.0 | Read. Its HiDPI-modes change rewrites the same display files as this release's mode table, so it does not apply; the idea (offering scaled modes) is implemented in our own mode table with plane scaling (`nmxfb_hidpi`) |
| luuumi-dev, luuumi-dev/nullarc (Radeon 780M/760M through RADV, 120 Hz display kext) | 8aba872560 | mixed, per its LICENSES/ | Read for ideas only. Ideas reimplemented in our own code: the hang watchdog (a stuck job's waves are killed after a few seconds) as amdgpu job timeouts and forced recovery (`nmx_hang_policy.h`), the hibernation wake (look at the device before resuming it, `nmx_wake_policy.h`), and the panel's brightness as a native macOS display parameter, mapped from macOS's range to the backlight register (`xkpi/bsdcompat/include/nmx_brightness.h`, `NMXBacklightHandler` in `xkpi/xnu/nmx_fb.cpp`, `tools/test_fb_brightness.py`). Nothing copied |
| watchthelight, watchthelight-labs/NvGfx (a fork of the NVIDIA driver) | 04f011e4c6 | PolyForm-Noncommercial-1.0.0 | Not part of this repository; see the NVIDIA driver tree's notes |

## Community work reimplemented in this release (Panther Lake virtual function and port-wide fixes)

Read for the findings, then written again here against Intel's 6.14 source and this tree's own files. Each change has a host
test that passes on the commit and fails on the one before; none of the community code or text was copied.

| Author and repository | Licence | What the project found | Where it is in this tree |
|---|---|---|---|
| ericek111, ericek111/vibe-nullmoth-xe3-qemu (macOS VM on a Panther Lake SR-IOV virtual function; 97 patches) | no licence file | The VF path is never enabled in 6.14; xe is never offered the GPU unless its PCI driver is named like drm-kmod's; the VF reads GMD_ID before the root GT has an MMIO base; GuC replies are not read before interrupts are installed; LinuxKPI's runtime-PM helpers are error stubs; a VF has no driver FLR; memory-interrupt bytes must be treated as set; three Xe3 context workarounds; the DRM node open (vnode, ENXIO after finit), clone-minor leak, interrupt flag left off, ETIME value, MSI for a function with no legacy line, power-on handled as a resume, multi-run kernel mappings, per-thread spin-lock nesting, page-table walker callback contract, cache write-out for non-write-back pages, read-only wiring fallback, reused process and thread identifiers, task references on wired ranges, opportunistic high-order allocations | `xkpi/fork_xe.py` (tools/test_xe_ptl_fork.py), `xkpi/override/src/nmx_linux_cdev.c` (test_cdev_rules.py), `xkpi/xnu/nmx_devfs.cpp` and `nmx_minor_table.h` (test_minor_table.py), `xkpi/bsdcompat/src/nmx_lock.c` (test_spin_nesting.py), `xkpi/override/xe/nmx_xe_pt_walk.c` (test_xe_pt_walk.py), `xkpi/bsdcompat/src/nmx_page.c` with `override/include/linux/{page,highmem}.h` (test_view_flush.py), `xkpi/bsdcompat/src/nmx_kernel.c` and `xkpi/xnu/nmx_mm.cpp` (test_stale_records.py, test_port_glue.py), `xkpi/override/src/linux_page.c` |
| ericek111 (same repository): display, sandbox and compositor work | n/a | NMXVGAFB, a virtio-gpu display, QEMU changes, sandboxed-client DRM access, translator and plugin changes for OpenGL | Not taken: they are VM-specific or belong to the NVIDIA driver tree's plugin; recorded here as the finder of the sandbox access problem (an App Sandbox profile denies `/dev/dri`; a client published through the accelerator is the way in) |
| Ved Prajapati, VedCloud2/CoreUltraGraphics | no licence file (third-party notices only) | On Meteor Lake 7D45: `Enabling uc failed (-5)` leaves the GT wedged, and a scan-out mapping of a GEM object that has no CPU mapping callback returns 102 | Noted as field facts for the GuC and scan-out paths; not changed here (cannot be proved without that hardware) |
| helemen7, helemen7/RedNavi (Navi 32 display and compute in a native kext) | BSD-3-Clause | A different architecture (own kext, not amdgpu); Navi 32 (1002:747E) is in this tree's safe-attach table and simulation (`tools/rdna4-sim`) | Nothing needed; id and attach logic already covered |

## Imported source for hardware video decode

| Project | Licence | What | Where |
|---|---|---|---|
| mickys/nvenc, commit 1e91845d6f (release 0.9.5), Copyright (c) 2026 mickys | MIT | `av1parse.c`, `av1parse.h` unchanged: the AV1 bitstream reader (OBUs, sequence header, the full uncompressed frame header with its reference state, tile groups). Cross-checked against this tree's own sequence-header parser by `tools/test_video.py` | `video/vendor/` |

## Read for reference only (nothing copied)

| Project | Licence | Why only read |
|---|---|---|
| mac-amdgpu (github.com/lemonade-sdk/mac-amdgpu, commit 99f17ba) | MIT | Measured timings on a gfx1201 card (sOS sign of life about 8 ms after the 20 ms handshake), "nonzero C2PMSG_81 is alive", and the kicker revision (1002:7551 rev C8) were taken as facts. No code was ported; once code is, its licence notice goes here. |
| AMDRadeonRDNA4 (github.com/RX4Darwin/AMDRadeonRDNA4.kext, commit 49f7f20) | BSD-3-Clause | Display-only path (IONDRVFramebuffer, BAR5, IP discovery). Read for the display plan; nothing used yet. |
| Cobalt64 `third-party/metal2vulkan-n48` | LGPL-3.0-or-later | Not combined with this repository. It is the same upstream as the NullMoth shader translator (also LGPL, a separate library), so its changes could go there, which is a separate decision. |
| Cobalt64 `src/dcn41`, `src/xlat12`, `tools/native` | MIT | Read for the display and Metal plan; nothing used yet. |
| Linux amdgpu display core (`display/`) | MIT | Not built by NMXGPU today. |
| Linux radeon driver | GPL-2.0 | Not used. GCN 1-2 support here comes from amdgpu's SI/CIK code (MIT) only. |
| WhateverGreen, Lilu (acidanthera) | BSD-3-Clause | Not read for this work. Their approach (patching and ID-spoofing Apple's own AMD drivers) applies to the cards Apple already drives, which NMXGPU leaves alone. |
| NootRX, NootedRed (ChefKiss) | ChefKiss Open Knowledge License v1 | Not read beyond the licence: it forbids any use with AI tools, so nothing from these projects is used or studied here. |
| OpenCore Legacy Patcher (dortania) | BSD-3-Clause (code); ships Apple binaries | Not used: its GPU support re-installs Apple's older AMD kexts, which are Apple's binaries. |

## GPU firmware (downloaded by setup, not part of this repository)

The AMD and Intel drivers load firmware from `/Library/NullMoth/firmware`, under the names Linux uses. Setup downloads
it from the linux-firmware repository at one pinned commit (`afabaf773c4c2e2c841429933a6a084a5af4d14d`), checks every file
against the SHA-256 in the list it carries (`nullmoth-gpu-firmware.txt` in the Mac app), and puts the licence texts beside
the files. Nothing is modified, converted or rebuilt. `tools/fw_licence_check.py <list> <WHENCE of that commit>` checks
that every file in the list has an entry in that commit's WHENCE that says "Redistributable" and that the licence text it
names is in the list; it passes for all 841 files.

| Licence text | Files | Covers | Terms that matter here |
|---|---|---|---|
| `LICENSE.amdgpu` | 698 | amdgpu: GFX, SDMA, PSP, SMU, IMU, MES, VCN, DMCUB and the other microcode of every AMD GPU generation | Redistribution in binary form, unmodified, free of fees; the copyright notice and the licence text travel with it; no reverse engineering, decompilation or disassembly |
| `LICENSE.i915` | 126 | i915: GuC, HuC and DMC for Skylake to Meteor Lake and the Arc A-series | Redistribution in binary form without modification; the notice and the disclaimer travel with it; no use of Intel's name to promote; no reverse engineering. The limited patent licence covers use of the firmware alone or with an operating system under an OSI-approved licence, and does not reach "any other combinations": this port runs the Linux driver on xnu (Darwin is APSL 2.0), and the licence does not license a combination with the rest of macOS |
| `LICENSE.xe` | 8 | xe: GuC, HuC and GSC for Lunar Lake, Battlemage and Panther Lake | The same terms as `LICENSE.i915` |
| `LICENSE.amdnpu`, `LICENSE.intel_vpu` | 6 and 3 | The NPU drivers (NMXNPU, not this product) | Redistribution in binary form with the notice; no reverse engineering |

Left out on purpose: `amdgpu/isp_4_1_1.bin`, the camera image-processor firmware. Its licence (`LICENSE.amdisp`) allows
redistribution only for products with the GFX 11.5.1 architecture and only under that agreement; the display and
compute driver asks for it as optional (`AMDGPU_UCODE_OPTIONAL`), so a card without it still starts. It is not in the
list and not downloaded.

The xe GSC images (`lnl_gsc_1.bin`, `ptl_gsc_1.bin`) are in the list but unused: the port has no GSC or MEI path, so
content protection is off and Panther Lake's HuC stays unauthenticated. No firmware from a vendor driver package is used.

## Licence texts

### Linux amdgpu (MIT, as in each file)

    Copyright Advanced Micro Devices, Inc.

    Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
    documentation files (the "Software"), to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
    to permit persons to whom the Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all copies or substantial portions of
    the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
    THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    COPYRIGHT HOLDER(S) OR AUTHOR(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
    CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
    IN THE SOFTWARE.

### Cobalt64 (MIT)

    MIT License

    Copyright (c) 2026 Navi48-MacOS contributors

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

### tinygrad (MIT)

    Copyright (c) 2024, the tiny corp

    Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
    documentation files (the "Software"), to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
    to permit persons to whom the Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all copies or substantial portions of
    the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
    THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
    CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
    IN THE SOFTWARE.

### libdrm and Mesa (MIT)

The `amdgpu.ids` and `amdgpu_devices.c` notices are the ones in those files (MIT, Advanced Micro Devices, Inc. and the
Mesa contributors).

### OpenCL: rusticl, LLVM, SPIR-V tools (shipped as binaries in the AMD/Intel package)

The optional OpenCL runtime (`gpu-userland/opencl`, made by `tools/make_opencl_bundle.sh`) is Mesa's rusticl frontend
running over Zink on RADV or ANV. Built from unmodified upstream sources; the licences below ship with it in
`Library/NullMoth/licenses/opencl/` (texts in `licenses/opencl/`).

| Component | Licence | Notes |
|---|---|---|
| Mesa (rusticl, Zink, NIR, mesa_clc) | MIT | `Mesa-license.rst` |
| LLVM and Clang 22.1.8 (`libLLVM`, `libclang-cpp`) | Apache-2.0 with LLVM exceptions | `LLVM-LICENSE.TXT` |
| libclc (OpenCL C library, compiled to SPIR-V for rusticl) | Apache-2.0 with LLVM exceptions, or MIT | `libclc-LICENSE.TXT` |
| SPIRV-Tools | Apache-2.0 | `SPIRV-Tools-LICENSE` |
| SPIRV-Headers | MIT-style (Khronos) | `SPIRV-Headers-LICENSE` |
| SPIRV-LLVM-Translator (linked statically) | University of Illinois/NCSA | `SPIRV-LLVM-Translator-LICENSE.TXT`; the notice and disclaimer must stay with the binary |
| Khronos OpenCL ICD Loader (commit 007c8e892f), built into the shim with its functions renamed | Apache-2.0 | `OpenCL-ICD-Loader-LICENSE` |
| Rust standard library and the build-time crates Mesa uses | MIT or Apache-2.0 | no separate files shipped |

macOS's own OpenCL framework does not read ICD files. `libnmxclshim.dylib` (the Khronos ICD loader with its functions renamed, plus dyld interposing of
the framework's) is inserted into a program by `nmx-opencl-run` so that its OpenCL calls reach rusticl; the runtime also needs `RUSTICL_ENABLE=zink`,
which that launcher sets.

### Video decode (AV1, VP9)

| Project | Licence | What is used | Where |
|---|---|---|---|
| WebKit (Apple Inc.), `VTVideoDecoderSPI.h` and `CMBaseObjectSPI.h` | BSD-2-Clause (text in each file) | Unmodified declarations of the VideoToolbox decoder plugin interface (structure layouts only) | `video/vendor/webkit-spi/` |
| mickys/nvenc `av1parse` (commit 1e91845d6f) | MIT | The AV1 frame-header, reference-state and tile-group parser | `video/vendor/av1parse.{c,h}` |
| dav1d (VideoLAN, Two Orioles), `dav1d_gaussian_sequence` (commit e5af12796d) | BSD-2-Clause | The Gaussian table of the AV1 specification's film grain synthesis; dav1d's film grain code is also the reference the synthesis is tested against (not shipped) | `video/vendor/gaussian_sequence.h`, `tools/test_filmgrain.py` |
| Khronos Vulkan headers (`vulkan/`, `vk_video/`) | Apache-2.0 or MIT | Compiled against, not copied into this repository | `video/nmx_vkdec.*`, `video/nmx_vkmap.h` |

AV1 and VP9 are royalty-free. H.264 and HEVC are not: Mesa leaves their decode out of its default build and its `video-codecs` help tells
distributors to consult legal counsel before enabling them. The userland recipe therefore builds them in only when the release owner sets
`NMX_VIDEO_CODECS` (for example `all_free,h264dec,h265dec`); at run time `libnmxvt` claims them only with the `NMXVT` switch on, only when the driver
exposes them, and never where macOS has a hardware decoder of its own. The H.264 and HEVC parsers (`video/nmx_h264.h`, `video/nmx_hevc.h`) are written
from the ITU-T H.264 and H.265 specifications and checked against an independent parser on streams made by x264 and x265.

### AppleALC pin configurations (BSD-3-Clause)

`xkpi/audio/nmx_pin_table.inc` holds the per-board pin default configurations from AppleALC's
`Resources/PinConfigs.kext` (commit ff01db21749271916d44605503499ceaa61d94b2), converted by
`xkpi/audio/tools/gen_alc_pins.py`. Copyright (c) 2016-2017, vit9696 and the AppleALC contributors, who wrote the
boards' entries. BSD-3-Clause (full text: xkpi/audio/APPLEALC-LICENSE.txt): redistribution and use in source and binary forms, with or without modification, are
permitted provided that the copyright notice, this list of conditions and the following disclaimer are retained, and
the names of the copyright holder and contributors are not used to endorse derived products.

LinuxKPI's `linux_rcu.c` (FreeBSD, BSD-2-Clause) is carried in `xkpi/override/src/linux_rcu.c`, made from the stock file by
`xkpi/fork_linux_rcu.py`: a read section ends on the epoch record it began on even when the reader migrated CPUs (finding
by ericek111, reimplemented here; `tools/test_rcu_migration.py`).

| change-48, change-48/xegfx-migrate (Arrow Lake on a fork of this stack; write-up of the run) | no licence file | Its notes record that `idr_preload` allocated with malloc inside a no-preempt section and panicked when three clients opened the device together | `xkpi/override/src/linux_idr.c` made by `xkpi/fork_linux_idr.py` (the allocation now runs unpinned); `tools/test_idr_preload.py`. Its negative results (a manually written plane address cannot double-buffer, a smaller backing buffer is refused by the compositor) are kept as design notes |

| prasadxev-stack, zep245/IrisXe-macos-driver (Tiger Lake fork of this stack): boot hang | PolyForm-Noncommercial-1.0.0 | The first mode set can sit for 90 s in `dma_fence_wait_timeout` on the boot framebuffer's fence because the wake-up is missed | `xkpi/patches/drm-kmod-i915-fencewait.patch`: the wait looks at the fence itself each millisecond, bounded, and commits with a notice (written here against drm-kmod; `tools/test_i915_fencewait.py`). Its backlight, HiDPI-mode, video-decode and plugin changes belong to other files of this tree or of the NVIDIA tree and are not reused |
