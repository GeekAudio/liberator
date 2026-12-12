# tools/

One line per script, by folder. `build/` makes and packages releases and kits, `check/` holds the release and source
checks, `corpus/` replays and mines the field machine corpus and the Spotlight dumps. Scripts import the ones in their
own folder by name; tests put all three folders on the import path. Run the tests with `tools/test-all.sh`.

- `test-all.sh`: The one test command: the Python tests in tests/, then every mac/tools/test_*.py harness (they compile Swift or cut

## build/

- `build_cpu_helper.py`: Compile the reviewed x64 static-CRT helper and write its exact package pin; no runtime or release action.
- `build_mtkwlan.sh`: Reproducible build of the SimpleMtkWlan (MediaTek Wi-Fi) kext that 1401 hosts on its mirror.
- `components_extra.tsv`: The 52 verified downloads (size and sha256 checked against a fresh download) that were reconciled into p1401/components.json; kept as the record of that check.
- `delta_classify.py`: Classifies the literal bytes of a bsdiff patch against Apple's base and our own objects (APL-AF6: what the laydown deltas carry).
- `dsc_header.py`: Reads the header of a dyld shared cache and compares two of them (APL-AF6: is the kit's DriverKit cache Apple's own).
- `dsc_patch.py`: The recipe (make/apply) that turns Apple's DriverKit dyld cache into the cache the kit needs, so the kit ships the recipe and never the cache.
- `dsc_sign.py`: Ad-hoc code signature for a dyld shared cache, byte for byte as the kit's cache carries it (sign/check).
- `engine_integrity.py`: Checks an unpacked 1401 Windows folder against its BUILD-MANIFEST.json (the Python twin of Engine.CheckEngineIntegrity).
- `gen_legacy_fw_manifest.py`: Builds p1401/legacy_nvidia_firmware.json from the pinned linux-firmware sha256 list (RNV-N7).
- `gen_nvlegacy_fw_list.py`: Writes mac/Resources/nullmoth-nvidia-legacy-firmware.txt, the per-chip NVIDIA firmware list the Mac setup fetches (RNV-N7).
- `kernel_patches_27.py`: Which OpenCore kernel patches written for macOS 26 can be carried to macOS 27, checked against both kernels.
- `patches_27.json`: (no description in the file header)
- `pin_author_releases.py`: Moves the build-repo rows of p1401/components.json onto the authors' own release assets (pinned by tag and sha256); report only unless --apply, --hash downloads assets that carry no digest.
- `print_versions.sh`: prints them beside the installed ones and warns on a mismatch; called by `mac/build.sh` and `windows_release.py`.
- `record_mirror.py`: Records every build dependency the engine can fetch, for the content-addressed mirror (p1401/mirror.py).
- `sync_common_sh.py`: Keeps the verbatim copies of kit/lib/common.sh blocks inside the installers equal to the source.
- `v3_kit.py`: Make a NullMoth v3 kit (macOS 27) from a configuration that has booted macOS 27.2.
- `versions.env`: the tool versions the builds were last run with.
- `windows_release.py`: Prepare and package a Windows candidate from verified release inputs.

## check/

- `audit_stderr.py`: Lists every `2>/dev/null` in the installer scripts and sorts it into probe (a read-only question whose failure is an
- `audit_unset.py`: Lists variables a shell script reads without a default and never assigns (what `set -u` aborts on).
- `check_capture_native.py`: Windows SDK ABI and actual read-only OS API verification for the packaged collector.
- `check_capture_source.py`: Validate capture source with the actual Windows APIs, separately from release assets.
- `check_cpu_fixtures.py`: Arms for nm_cpuinfo: python3 -I test_cpuinfo.py <fixtures binary>. Each scenario is the real core on a fake CPU.
- `check_cpu_native.py`: Compile with the actual Windows SDK and verify the fixed helper through a staged owned worker.
- `check_job_native.py`: Prove the owned kill-on-close worker also terminates a real descendant on Windows.
- `check_peripheral_native.py`: Actual SDK positive/width-negative checks; host observations are performed only in the owned worker.
- `check_report_reliability.py`: Compile and run the production Windows local-report lifecycle fixtures.
- `check_windows_package.py`: Run non-destructive checks with the exact Python and executable being packaged.
- `compare_amd_kernel_patches.py`: Does one AMD kernel-patch list cover another?
- `device_map_abi.py`: Real Windows SDK ABI check for p1401/devicemap.py, for the Windows CI runner (MSVC or clang-cl with the Windows SDK):
- `driver_tree.py`: Finds the NVIDIA driver checkout the app/driver contract tests read and stops unless it is a released commit.
- `firmware_resources_abi.py`: ABI check for p1401/fwres.py.
- `peripheral_sdk_check.py`: Generate SDK layout assertions and CPU-only constant checks; no native probes run.
- `report_lines.py`: Reads the radio ids, audio function list and input line from a reached-desktop report for the census.
- `ScanEvidenceCheck.cs`: (no description in the file header)
- `test_windows_acpi_consent.py`: The Windows app sends a scan's ACPI tables (acpi-bundle.zip) with a failed-run log only when the consent text it showed
- `windows_capture_abi.c`: define _WIN32_WINNT 0x0A00

## corpus/

- `_bundle_build.py`: Runs `python -m p1401 <args>` for the replay tools with one change that is about this host, not the builder: macOS refuses to
- `cache_region.sh`: read-only PC tool: copies a virtual-address range out of the dyld shared cache files (the coalesced GOT that cache stubs jump through belongs to no image). Used by `fdump_natives.sh`.
- `cpu-census-where.sh`: ROM-S1 follow-up: where the BMI, AVX and SSE4.1 instructions of an x86_64 Mach-O sit, and whether the function around each looks feature-checked.
- `cpu-census.sh`: ROM-S1 offline census: how many SSE4.1, SSE4.2, POPCNT, CRC32, AVX, AVX2 and BMI instructions an x86_64 Mach-O contains, with positive and negative controls first.
- `efi_rules_corpus.py`: Runs the EFI rules over uploaded stick configs and the OpenCore log each one sent with it, read-only.
- `efi_rules_vectors.py`: Writes mac/tests/efi_rules/vectors.json: cases the Python checker decides, which the Mac app's Swift checker must
- `fdump_natives.sh`: read-only PC tool: dumps the x86_64 code of the native Spotlight libraries to /var/tmp/fdump (dyld_info reads the shared cache). Pull the folder back; feed it to `retwidth/`.
- `field_stream_census.py`: Read-only census of how long Apple download streams last before a network cuts them, from collected write logs.
- `machine_bundle_replay.py`: Replays the builder over a Send-logs bundle that carries the firmware's ACPI tables.
- `machine_census.py`: Census of every component class seen in the field, and what the builder does for each device ID.
- `machine_corpus.py`: Collects every distinct PC hardware fingerprint the field has sent and writes the committed replay corpus.
- `machine_gate.py`: The replay gate: what the builder must satisfy for every PC the field has sent.
- `machine_knowngood.py`: Known-good evidence from the Mac side: what machines that reached the desktop were actually running.
- `machine_replay.py`: Replays the builder's hardware decisions over every PC fingerprint in tests/corpus/machines.json.gz.
- `mine_known_machines.py`: Builds p1401/known_machines.json entries from the stick logs, by CPU.
- `n5-census.py`: RNV-N5 offline step: does upstream NVK's nouveau kernel backend compile inside the tree build_nvk.sh produces?
- `untyped_import_census.py`: read-only (otool): per arm64e binary, imports the typed door covers, imports in the 8-bit-return tables, and imports whose return width nothing classified.

## Other folders

- `runtime/`: files the Windows engine carries at run time; referenced by path from the packaging scripts.
- `retwidth/`: return-width scanner for x86 functions (`retwidth2.py`), the dyld_info-to-scan-input converter, `stubmap.py` (names the cross-image stubs from the PC's address lookup), and `census_native.py` (imported-and-native census against the 8-bit tables, stubs resolved to declared widths). The names it cannot prove are listed in `docs/native-return-width-unproven.md`.
  The scanner needs `llvm-objdump` and either `llvm-mc` or Clang's integrated assembler. It checks
  `PATH` and common macOS toolchain locations. Set `LLVM_OBJDUMP`, `LLVM_MC` or `CLANG` to select
  specific executables. Clang is used when `llvm-mc` is absent.
- `census/`: the Linux driver census and link-closure scripts (Wi-Fi, sound, NVIDIA) the port plans are measured with.
- `runs/`: hardware runs R1 to R19, one read-only script each, in the order `runs/ORDER.md` gives.
