# xe on Meteor Lake, Arrow Lake and Lunar Lake: port status, patches, next checks

Scope: the NullMoth LinuxKPI port of Linux 6.14 xe, extended to Meteor Lake / Arrow Lake (Xe_LPG, GMD_ID 12.70/12.71/12.74) and Lunar Lake (Xe2_LPG, 20.04) on
macOS 26. Source work only: nothing here was run on a GPU.
Upstream files were read at tag v6.14 (each MIT: SPDX line or the MIT permission text); nothing GPL was copied.

## 1. What the port already has (measured)

| Area | State | Evidence |
|---|---|---|
| xe source | Linux 6.14 xe, 193 sources; GPL files replaced, never built | the port's README, `xkpi/all-xe.sh:16-31` |
| Build | "the kext links and kmutil binds it against macOS 15.8.1"; 0 warnings. Some build machines have no `xe-src` tree, so the xe objects are not rebuilt there | build logs |
| Hardware | never run on an Intel GPU | none |
| MTL/ARL/LNL in xe's own table | already in 6.14: ARL+MTL use `mtl_desc` (`require_force_probe`), LNL `lnl_desc` (no force probe); GMD_ID map 1270/1271/1274 -> Xe_LPG, 2004 -> Xe2, media 1300 -> Xe_LPM+, 2000 -> Xe2 | 6.14 `xe_pci.c:330-340, 359-374, 390-399` |
| Who drives what today | i915: Gen9 to Arrow/Meteor Lake; xe: Lunar Lake, Battlemage, Panther Lake (forced ids). MTL/ARL go to i915 only because i915 registers first and the first driver whose table matches wins | the port's README, `override/xe/nmx_xe_module.c:6-10,21-22`, `bsdcompat/src/nmx_bus.c:529-545,641`, `override/src/linux_pci.c:296-327` |
| Display | xe builds drm-kmod's 6.14 i915 display; display 14 (xe_lpdp) and 20 (xe2_lpd) exist in 6.14. xe runs with `probe_display = true` always; only i915 has the "keep display off below level 3" switch | `all-xe.sh:7-9`, `cc-xe.sh:1-5`; 6.14 `intel_display_device.c:1451-1466`; `nmx_xe_module.c:27`; `xnu/nmx_kext.cpp:631-632` |
| Firmware names | 6.14: MTL `i915/mtl_guc_70.bin` (min 70.29.2), `i915/mtl_huc_gsc.bin`, `i915/mtl_gsc_1.bin` (release 102); LNL `xe/lnl_guc_70.bin`, `xe/lnl_huc.bin`, `xe/lnl_gsc_1.bin` (104). DMC: display 14.00 -> `i915/mtl_dmc.bin`, 20.00 -> `i915/xe2lpd_dmc.bin`. Kext reads `/Library/NullMoth/firmware/<linux name>` | 6.14 `xe_uc_fw.c:109-134`, `intel_dmc.c:97-126,174-185`; nmx `xnu/nmx_platform.cpp:33` |
| GSC | HECI child device stubbed; MEI proxy absent (`CONFIG_INTEL_MEI_GSC_PROXY` not set; component stub). HuC is authenticated through the GSC before the proxy start, which then fails with -ENODEV -> GSC marked LOAD_FAIL | `override/xe/nmx_xe_heci_gsc.c`, `nmx_xe_compat.h:214-222`; 6.14 `xe_gsc.c:293-302,370-374`, `xe_gsc_proxy.c:319-320,441-443` |
| PAT / caching | 6.14 has the MTL table (`xelpg_pat_table`, WB=3 WT=1 UC=2) and Xe2 table (LNL); Xe_LPG+ page tables are CPU write-combined. The port keeps the kernel's own view of system pages cached and flushes a page when it leaves write-back | 6.14 `xe_pat.c:81,120,383-405`, `xe_bo.c:384-392`; nmx `bsdcompat/src/nmx_page.c:738-766` |
| Stolen memory | Graphics >= 12.70 finds stolen through BAR2 (`detect_bar2_integrated`) | 6.14 `xe_ttm_stolen_mgr.c:121,226-227` |
| Related fixes | `fork_xe.py`: runtime-PM answers always awake (LinuxKPI returned -EINVAL and "dropped every reply" from the GuC), xe's pci_driver named "drmn", memory-IRQ, VF paths | `xkpi/fork_xe.py` |

Ids covered: 7D40/7D45/7D55/7DD5/7D67/7D41/7D51 and 6420/64A0/64B0. 6.14 `pciids.h:797-841` also has
7D60 (MTL), 7DD1 and B640 (ARL); all 13 are routed. No firmware named `xe2lpg` exists in linux-firmware `xe/` or `i915/`
at a42217fc (tree listing); Xe2_LPG uses the `lnl_*` files and display 20 the `xe2lpd_dmc.bin`.

## 2. Patches written (`patches/`, sources in `port/new`, pristine copies in `port/orig`)

- `0001-intel-route-mtl-arl` (`linux_pci.c`, `nmx_kext.cpp`, new `bsdcompat/include/nmx_intel_route.h`): Meteor/Arrow
  Lake are offered to exactly one driver in `linux_pci_find`: i915 by default, xe with boot argument `nmxintelxe=1`.
  xe's pci_driver is recorded as it registers (both may be named "drmn"). The flag is a variable defined in
  `linux_pci.c`, so NMXNPU (links `linux_pci.c`, not `nmx_kext.cpp`, `kext-npu/build.sh:14`) still links.
- `0002-xe-render-only-and-mtl-lnl-fork` (`nmx_xe_module.c`, new `override/xe/nmx_xe_bootfb.c`, new `fork_xe_mtl.py`):
  MTL/ARL ids added to xe's force_probe (inert unless routed); render-only attach for MTL/ARL-on-xe and LNL below
  level 3 (the i915 rule): display code off for that one attach, and the firmware plane's GGTT range reserved before
  `xe_ggtt_initial_clear` (6.14 `xe_ggtt.c:272-284,380-382`), which with display off would point the live scanout at
  the scratch page. GSC: one log line saying the proxy needs MEI (state untouched). The fork stops if the runtime-PM
  edit of `fork_xe.py` is missing.
- `0003-tests`: `tools/test_intel_route.py` (route header = force_probe = 6.14 pciids.h; mutant caught: 5/5 ok) and
  `tools/test_fork_xe_mtl.py` (on real 6.14 `xe_ggtt.c`/`xe_gsc.c`: placement, re-run, missing prerequisite, changed
  anchor: 6/6 ok). Both run with python only.
- `0004-all-xe-hook`: `patch --dry-run`: all four apply
  cleanly.
- `firmware/xe_fw_pins.sh, xe_fw_fetch.sh`: linux-firmware a42217fc (the commit 1401's `package/dmc_pins.sh` pins),
  SHA-256 for 8 blobs + LICENSE.i915/xe, measured on download; `mtl_dmc.bin` equals the existing pin (control). Run
  once into an empty folder: fetch rc 0, re-run "already in place", a wrong pin refuses (rc 1, nothing left). WHENCE
  versions: MTL GuC 70.53.0, HuC 8.5.4, GSC 102.1.15; LNL GuC 70.72.1, HuC 9.4.13, GSC 104.0.5.

Older platforms: Tiger Lake to Raptor Lake ids are not in the route header, so `linux_pci_find` is unchanged for them;
without `nmxintelxe` i915 keeps MTL/ARL exactly as before; Battlemage and Panther Lake attaches never set render-only;
the GGTT hook returns at once unless render-only was set; the GSC line needs a loaded GSC (MTL/LNL only). **One
deliberate change**: Lunar Lake at levels 1-2 now comes up with xe display off (today xe drives it). Revert = drop the
`nmx_intel_is_lnl` term in `nmx_kext.cpp`.

## 3. User space: ANV
How the tree builds Mesa: the port's README (Mesa bffd919 + `patches/mesa-macos.patch`, cross file
`tools/x86_64-macos.ini`, `-Dvulkan-drivers=amd,intel -Dgallium-drivers= -Dplatforms= -Dtools=drm-shim`, on the build Mac);
NVK in the driver repo `build/build_nvk.sh:84-130` (pinned base, host mesa_clc from the same tree, LC_UUID-stable).
Plan for MTL/LNL: no new driver code or build flags. ANV at bffd919 already compiles its xe backend unconditionally
(`src/intel/vulkan/meson.build:184-190`) and knows MTL/ARL/LNL (`intel_device_info.c:1110-1143,1216`). Gaps:
1. The 41/41 chip matrix (`tools/vk_chip_matrix.sh`) ran ANV's **i915** backend only: the noop shim is i915-only
   (`intel_noop_drm_shim.c:591`, 0 xe ioctls). Write an xe noop shim (DEVICE_QUERY config/engines/mem_regions/gt_list/
   hwconfig, VM_CREATE/BIND, EXEC_QUEUE_CREATE, GEM_CREATE/MMAP_OFFSET, EXEC, WAIT_USER_FENCE) and rerun mtl/arl/lnl.
2. uAPI: Mesa's `xe_drm.h` has 47 names 6.14 lacks; every use in the 9 xe files read is behind a probe or a config
   flag (e.g. `intel_gem.c:116-130,145-153`, `xe/intel_device_info.c:76-82`). Full-tree grep still to do.
3. MTL on xe logs "experimental" unless `INTEL_XE_IGNORE_EXPERIMENTAL_WARNING=1` (`intel_device_info.c:1976-1981`);
   MTL+ need the GuC hwconfig table, so ANV depends on GuC loading.
4. Mesa's MTL PAT choice (cached_coherent=3, WC=1, `intel_device_info.c:1117-1127`) must meet xe's table (WB=3) and the
   port's CPU-side WC mapping.

## 4. Open questions that only real MTL/ARL/LNL hardware answers
GMD_ID per SKU and stepping workarounds; GuC 70.53/70.72 against a 6.14 driver that asks for 70.29.2; GSC
102/104 load and HuC authentication without MEI; whether the firmware screen survives a render-only attach (GGTT keep,
BAR2/stolen as the firmware sized it); no-LLC coherency with the port's cached kernel view; MSI for the media GT and
GSC under IOPCIFamily; level-3 display handover with DMC; ANV on xe through NMDRM and the Metal plugin.

## 5. First five hardware tests
1. Build Mac: patches + `all-xe.sh` 0 failed, both python tests, NMXGPU + NMXNPU link, kmutil collection link.
2. MTL/ARL, `nmxintel=2` without `nmxintelxe`: i915 claims it as today (negative control: the route is inert).
3. Same machine with `nmxintelxe=1`: xe claims; log shows GMD_ID 12.7x / media 13.00, "kept the firmware's scanout",
   GuC running, HuC authenticated, the GSC proxy line; the screen is unchanged.
4. LNL `nmxintel=2`: xe render-only, screen kept, GuC/HuC/GSC as above.
5. ANV on the real device: `tools/drmlist` then `vkprobe` (device + `tools/fill.comp` compute pipeline, read back),
   MTL with `INTEL_XE_IGNORE_EXPERIMENTAL_WARNING=1`. Level 3 (display on, DMC) only after 2-5 pass.

## Build result (build Mac)

- all.sh 904/904, all-i915.sh 274/274, all-xe.sh 194/194, rt.sh 77/77, npu 75 + 48; 0 warnings everywhere.
- Changes the build needed on top of the patches: `nmx_xe_bootfb.c` includes `xe_bo.h` (XE_PAGE_SIZE) and casts it to
  u64; `ccxx.sh` copies `nmx_intel_route.h` for the IOKit side; the render-only setter moved to `linux_pci.c` and calls
  a hook xe sets as it registers, because kext/build.sh folds xe into one object that exports nothing.
- NMXGPU 15,454,504 B and NMXNPU 1,255,832 B: every kernel import resolves in the macOS 15.8.3 and 26 kernel
  collections, and `kmutil print-diagnostics` reports Dependencies: OK on both.
- Not measured: anything on a Meteor Lake, Arrow Lake or Lunar Lake machine.

## ANV on xe, offline (build Mac, Mesa bffd919 x86_64 build)

- `patches/mesa-xe-noop-shim.patch` adds `intel_xe_noop_drm_shim`, an xe counterpart of Mesa's i915-only noop drm-shim.
  Every answer (config, memory regions, GT list, engines, hwconfig, topology) comes from Mesa's own device table for
  the chosen id; submissions do nothing and fences signal at once.
- `tools/vk_xe_matrix.sh`: all 13 routed ids (MTL 7D40 7D45 7D55 7D60 7DD5, ARL 7D41 7D51 7D67 7DD1 B640, LNL 6420
  64A0 64B0) create a Vulkan device and a compute pipeline through ANV's xe backend. Controls: the i915 shim on MTL still
  passes, and the xe shim with its GT topology query made to fail stops device creation (rc 2), so ANV really used it.
- This proves ANV's xe path on these ids against a kernel that answers like xe; it says nothing yet about the port's
  own xe answers on a real chip.

