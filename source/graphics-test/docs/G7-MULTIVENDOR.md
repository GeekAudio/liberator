# G7: several GPUs of different vendors, one card per process

The plugin (driver tree, `plugin/`) already runs **one card per process**: `nvmtl_vk_set_accelerator(port)` records the vendor
of the first accelerator the process meets (`g_vendor`, first wins), the Vulkan loader and ICD follow it (`nvmtl_vk_icd_json`,
`nvmtl_icd_lib_path`), and `-[NVMTLDevice initWithAcceleratorPort:]` refuses a second vendor's accelerator in the same
process ("no second device"). A process bound to an AMD or Intel card therefore already uses RADV or ANV. Two things stop a
PC with an NVIDIA card **and** an AMD/Intel GPU from giving each application the card the user chose:

1. **Selection spans only NVAccel.** `nvmtl_card_wanted()` (NVMTLDevice.m) returns YES for anything that is not an `NVAccel`,
   and its ordinal and `NVMTL_CARD` assignment count NVIDIA cards only. A process is bound to whichever accelerator macOS
   hands it first, whatever the assignment says.
2. **The render node is not passed.** NVK is told its card by `NVK_ACCEL_ID`; RADV and ANV pick a device from the nodes they
   find, so on a machine with two AMD/Intel GPUs the wrong node can be opened.

## The change (driver tree, to apply in `nvmtl_vk.c`)

In `nvmtl_card_wanted`:

- treat `NMXAccel` like `NVAccel`: `if (!nvmtl_multi_gpu_on() || !port || !(conforms NVAccel || conforms NMXAccel)) return YES;`
- enumerate both classes into one id list (`IOServiceMatching("NVAccel")` and `("NMXAccel")`), sort by registry id, so the
  ordinal and `NVMTL_CARD` index every Metal-capable card in the machine in one order;
- `NVAccelPrimary` stays an NVIDIA property; an `NMXAccel` has no primary (`prim = -1`) unless NMXAccel publishes one;
- for an accepted NMXAccel set `nvmtl_card_registry_id` as now and export `NMX_ACCEL_ID` (the registry id) for the render-node
  choice below, instead of `NVK_ACCEL_ID`.

In NMXGPU (this repository), publish the DRM render node name on the accelerator's PCI parent (`nullmoth-render-node` =
`renderD128`, set by `nmx_drm_os.c` when it makes the node), and have the plugin set `MESA_VK_DEVICE_SELECT` /
`DRM_RENDER_NODE`-style device choice from it before `vkCreateInstance`, so RADV/ANV open that node.

`g_vendor` stays a per-process value on purpose: with one card per process it **is** per-device state, and a process that is
handed a second vendor's accelerator is refused, as now. No process-wide multi-vendor Vulkan is needed.

## Why this is not applied here

`nvmtl_vk.c` and `NVMTLDevice.m` belong to the driver tree and are maintained there; the change above is small but
cannot be proven without a machine with two GPUs of different vendors. The selection logic (`nvmtl_card_select.h`) is pure
and gets a host test with the change; the node publication is the NMXGPU half.

## Thunderbolt eGPU

PCI matching is dynamic, so an eGPU is offered to NMXGPU when it appears. Not covered: surprise removal while a client holds
the render node (the DRM layer's unplug path is untested here) and the attach thread's behaviour when the boot guard marker is
set by another GPU's attach. Both need the hardware.
