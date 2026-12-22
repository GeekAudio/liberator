# RNV-N6: what the Metal plugin needs from Vulkan, against what NVK reports before Turing

Offline analysis, nothing run. Two sources, both read today:
- Plugin: `plugin/nvmtl_vk.c` at driver origin/main 45040e97 (12,033 lines; the working branch has the same file with other line numbers, so the main tree was used). Device creation is lines 1202-1500.
- NVK: `src/nouveau/vulkan/nvk_physical_device.c` from Mesa main today (2,183 lines). The shipped NVK is built at `MESA_BASE` 17ca6174; the gates below must be re-read at that commit before any decision (UNVERIFIED that they are unchanged).
NVK class thresholds: `KEPLER_A` (GK104/106/107), `KEPLER_B` (GK110, GK208), `MAXWELL_A` (GM107, GM108), `MAXWELL_B` (GM200 and later Maxwell 2), `TURING_A`. Pascal is above `MAXWELL_B` and below Volta; `info->sm` is 60/61 for Pascal, 70 for Volta.

## Result in one line
The plugin has exactly **one hard gate** (`shaderInt64`, line 1443), and NVK reports it true on every generation (`nvk_physical_device.c:397`). So no pre-Turing card is refused at device creation. Every other need is probed and degrades to a flag; what is lost is listed below.

## Table

| need (plugin) | what the plugin does without it | Kepler (A, B) | Maxwell 1 (GM10x) | Maxwell 2 / Pascal | NVK line |
|---|---|---|---|---|---|
| `shaderInt64` | refuses the device, returns -1 (1443) | yes | yes | yes | 397 |
| `bufferDeviceAddress` | set unconditionally (v12) | yes | yes | yes | 463 |
| descriptor indexing set for bindless textures (`g_bindless`, 1416: 12 flags) | bindless textures off, "set 2" unused | yes (descriptorIndexing, nonuniform storage image arrays, update-unused-while-pending all true) | yes | yes | 434, 441, 451 |
| `scalarBlockLayout` | argument table not scalar (`g_scalar_layout`, 1412) | yes | yes | yes | 456 |
| `shaderFloat16` (`g_float16`, 1367) | half math emulated or refused by the translator: UNVERIFIED which | **no** | **no** | **no** (needs sm 70, Volta) | 432 |
| `vulkanMemoryModel` and device scope (1368-1369) | Metal memory-order features reported absent | **no** | yes | yes | 466-467 |
| `storageBuffer16BitAccess`, uniform 16-bit | 16-bit storage paths off | yes | yes | yes | 413 |
| `VK_KHR_cooperative_matrix` (`g_coop_matrix`, 1398: needs float16 AND memory model AND the extension) | simdgroup matrix off | no | no | no (needs TURING_A) | 129 |
| `VK_EXT_descriptor_buffer` | not used by the plugin's list above | no | yes | yes | 248, 648 |
| `VK_EXT_sample_locations` (kWant list, 1207) | custom sample positions off | no | no | yes (MAXWELL_B) | 299 |
| `VK_EXT_extended_dynamic_state3`, depth clip enable, provoking vertex, mutable descriptor type | used when present | yes | yes | yes | 259, 246, 296, 280 |
| `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` (1203; `g_rt`) | ray tracing off | no hardware RT | no | no | not in NVK's list above Turing |
| robustBufferAccess, independentBlend, dualSrcBlend, tessellation | probed, flags set | yes | yes | yes | 357-364 |
| `shaderStorageImageReadWithoutFormat` | read-without-format textures not usable | **no** | yes | yes | 388 |
| `shaderInt8` | passed through | yes | yes | yes | 433 |

## What this decides
1. **Device creation never fails on Kepler, Maxwell or Pascal.** The floor is not "Maxwell 1 and newer" by the hard gate; the question is the quality of what runs.
2. **FP16 is absent on every pre-Turing card** (sm below 70). If the translator needs a fallback for half-precision shaders, it needs it for all three generations, not only Kepler. The existing half oracle (memory notes list `mtlhalf`) is the place to prove the fallback: run it against an NVK without shaderFloat16 (a Vulkan device with the feature forced off in the plugin, no hardware needed) before any card is involved. UNVERIFIED that such a switch exists in the plugin.
3. **Kepler additionally lacks the memory model and storage-image read-without-format**, so it has two more losses than Maxwell 1. This keeps "Maxwell 1 and newer accelerated, Kepler display-only" as the safe floor named in the route (section 7, item 3), but it is a policy choice, not a hard gate.
4. **Ray tracing and cooperative matrix are off on all three**: a Metal GPU family for these cards must not claim them.
5. **Identity.** The plugin reports an Apple GPU family derived from what is available; the choice per generation (what Metal family to claim) is not made here. Needed: the table in `rel/driver/plugin` that maps features to the reported family, read once. NOT done.

## Offline checks left (no hardware, mini only)
- Re-read the NVK gates at `MESA_BASE` 17ca6174 (one `git show`, then diff against the lines above).
- Force `shaderFloat16` and `vulkanMemoryModel` off in the plugin's probe and run the existing oracles on a Vulkan device that really lacks them (RADV on an AMD host or a software ICD). Not run.
- Hardware, later (N8): one card per generation.
