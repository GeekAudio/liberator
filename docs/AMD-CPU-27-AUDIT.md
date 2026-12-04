# AMD processors on macOS 27: the kernel-patch audit

What is established offline; the hardware proof (a Ryzen PC reaching the desktop on 27) is still open.

- The pinned AMD_Vanilla file (commit `a174cca8`, `p1401/components.json`) holds 27 kernel patches. Every one stops at
  Darwin 25.99.99 or lower, so none applies on macOS 27 by itself.
- `tools/build/kernel_patches_27.py` checks, against the macOS 26 and macOS 27 kernels, which of the patches that cover macOS 26
  still find the same code in the same functions on 27. Result recorded in `tools/build/patches_27.json`:
  - 14 carried: 13 are AMD_Vanilla entries unchanged; 1 is the CPUFAMILY_INTEL_PENRYN entry with its symbol written
    `_cpuid_set_info` instead of `_cpuid_set_info ` (the trailing space in the upstream file means OpenCore never found the
    symbol, on macOS 26 as well).
  - 3 left out, each with its reason in the file: the upstream form of that same PENRYN entry (replaced by the corrected one),
    CaseySJ's "disable 10 bit tags" (its target does not exist on macOS 26 either), and Visual's non-monotonic time patch
    (it would also change two unrelated functions).
  - 2 of ours (`patches_27_own`) replace Visual's patch, one per function (`_thread_block_reason`, `_thread_dispatch`).
- The kit therefore carries 16 patches for Darwin 27. `tests/test_amd_darwin27_coverage.py` fails when that number or the
  origin of any of them changes.
- Not covered here: patches written for versions below macOS 26 (they are not considered), the engine on an AMD machine,
  and any run on hardware.
