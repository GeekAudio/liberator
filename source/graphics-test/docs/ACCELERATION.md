# Metal on AMD and Intel GPUs: where it stands

This is the original goal of the lane: a Metal app on an AMD or Intel GPU that NMXGPU drives, through Mesa's Vulkan
drivers behind the NullMoth Metal plugin, the same design as NVIDIA's NVK.

## What exists (built, staged since 2.x, off unless the driver is turned on)

| Layer | What | Where |
|---|---|---|
| Kernel | NMXGPU: amdgpu, i915 and xe on xnu; DRM render nodes `/dev/dri/renderD*`, `DRM_IOCTL_GET_PCIINFO`, GPU memory mapping through node ioctls | `xkpi/` |
| Accelerator | NMXAccel: the NVIDIA accelerator source built with `-DNMX_ACCEL` (IOAcceleratorFamily2 under its own class names), matched to AMD/Intel display functions and started only on a device NMXGPU claimed. Built per macOS (15 and 26) | `accel/` and the driver tree's `kexts/NVRM/accel` |
| Plugin | The Metal plugin reads the vendor of the accelerator it was made on and loads RADV (0x1002) or ANV (0x8086) instead of NVK; the vendor is a process-wide choice. GCN 3/4 get RADV's 16-bit option; NVIDIA-only paths (SASS, NVDEC/NVENC, family VRAM sharing) stay off | the driver tree's `plugin/` (`nvmtl_vk_vendor`) |
| Userland | Mesa 26.3-devel RADV and ANV, libdrm for Darwin, `amdgpu.ids`, installed beside NVK only when the driver is on | `patches/`, README |
| Present | Metal renders headless; frames are copied into the IOSurfaces WindowServer composites into NMXGPU's framebuffer (`docs/DISPLAY.md`) | |

## What is proven without a GPU

1. **Device and pipeline on 41 chips** (`tools/vk_chip_matrix.sh`): every AMD generation from Pitcairn to RDNA 4 and every
   Intel generation from Skylake to Panther Lake creates a Vulkan device and compiles a compute pipeline through the drm-shim
   noop kernel. Result: 41 of 41.
2. **The game-shader corpus, per chip** (`tools/accel_proof.sh`, results in `docs/accel-proof/summary.txt`): 335 SPIR-V
   modules produced by the Metal translator from a real game's shader cache (compute, vertex, fragment; every entry point
   built into a real `VkPipeline`, nothing executed) after the plugin's own capability gate, on 12 chips:

   | Chip | Entry points built | Failed | Refused by the plugin's capability gate |
   |---|---|---|---|
   | Strix Point (RDNA 3.5), Navi 33, RDNA 4 (gfx1201), Lunar Lake, Battlemage | 335 | 0 | 0 |
   | Renoir, Skylake, Tiger Lake, Alder Lake, Meteor Lake, Arrow Lake | 334 | 0 | 1 |
   | Polaris 12 | 280 | 0 | 55 |

   A module the gate refuses is one the chip cannot run correctly (Polaris 12 lacks features the 55 need), so the plugin
   does not build a pipeline for it. No module reached the compiler and failed.
3. **Safe attach** for every AMD family, 240 arms with a negative control (`tools/rdna4-sim/run.sh`), and the id routing and
   policy tests listed in the README, so the kernel side reaches the point where the renderer can open the node.

## What is not proven

The kernel driver attaching on a given AMD or Intel GPU, a command submission reaching the hardware, and a frame going from
the renderer to the screen have not been run on any AMD or Intel GPU other than one GCN 1 test card that initialised
amdgpu. The first thing an owner of a supported GPU runs is the driver in `nmxamd=1` or `nmxintel=1` mode (level 2 claims the
GPU for rendering only and leaves the screen with the firmware), then any Metal app. The steps between "the node opens" and
"a pipeline runs" are Mesa's own and are the ones items 1 and 2 above exercise.
