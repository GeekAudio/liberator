# NullMoth Golden Gate: driver package (macOS 27.2, build 26B123)

Installs the NullMoth NVIDIA driver for macOS 27: the kernel extensions and their kernel collection, the loader that
hands the collection to the kernel at start-up, and the Metal driver with its Vulkan back end and settings.

1401 runs this for you in the last step of Golden Gate. By hand:

    sudo bash install-driver.sh              shows what it would do, changes nothing
    sudo bash install-driver.sh --apply      installs
    sudo bash install-driver.sh --uninstall  puts back every file it replaced and removes every file it added
    sudo bash install-driver.sh --system "/Volumes/X" --data "/Volumes/X - Data" [--local-ai] [--dry-run | --apply | --uninstall]

Every file is checked against MANIFEST before anything is touched. A replaced file is kept first under
`/Library/NullMoth/golden-gate/driver/orig`. It writes one log, `/Library/NullMoth/golden-gate/driver/install.log`.
It refuses any macOS build but 26B123.

Maxwell and Pascal cards (experimental, only when asked for): `--legacy-nvidia` installs a second collection in place
of the standard one: NVIDIA's own 387 resource manager behind NullMoth's bridge (NVRMLegacy). It is chosen only on a
machine with a Maxwell or Pascal card (device id 1340-1d7f) and no card the standard driver takes.

The kit cannot carry NVIDIA's web driver, so the collection is made on the user's machine. Golden Gate's finish step
does it from macOS 26 (macOS 27's kmutil does not link x86_64 collections) with `legacy-27.sh`:

- it downloads NVIDIA's package from NVIDIA and checks it against the pin (size and SHA-256);
- it takes the four resource-manager extensions;
- it sets NVIDIA's OS lock to the macOS 27 build;
- it links them with `legacy/NVRMLegacy.kext` (this package) and the six NullMoth extensions in `payload`.

The result goes into a private copy of this package as

    MANIFEST-legacy                 the same line format as MANIFEST
    payload-legacy/Library/KernelCollections/AuxiliaryKernelExtensions.kc
    payload-legacy/Library/Extensions/{NVDAStartupWeb,NVDAResmanWeb,NVDAGM100HalWeb,NVDAGP100HalWeb,NVRMLegacy}.kext/...

A package that carries those two already is used as it is. When the collection cannot be made, the standard driver is
installed instead, and so it is by install-driver.sh whenever the request finds no collection in the package.
MANIFEST-legacy may name only that collection and those five extensions. The choice is remembered
(`/Library/NullMoth/golden-gate/driver/legacy-nvidia`); `--no-legacy-nvidia` takes it back, and the next install then
removes the five extensions it placed. `--uninstall` removes whatever either list placed.

The auxiliary-collection loader runs under the kit's own names: job `com.nullmoth.auxkcload`
(`/System/Library/LaunchDaemons/com.nullmoth.auxkcload.plist`, which launchd starts early) and program
`/Library/NullMoth/bringup/auxkcload`. An earlier kit put them on Apple's names (`com.apple.kernelmanagement.auxkcload`,
`/usr/libexec/auxkcload`); an install removes those two files when, and only when, their content is the kit's own.
`auxkcload-job.sh` holds the shared logic.

## First Dock menu on the RTX 3080

On 26B123 the first DockHelper window initializes Metal. NVMTL loads the Nouveau Vulkan
library, whose generated dispatch tables ask dyld to search all loaded images for 2,964
optional implementations. The stock library uses a single flat lookup ordinal for these
weak imports. All were null on the tested stack.

For a single 10de:2206 and the matching Beta 11 NVMTL and NVK hashes, the installer stages
a copy with that ordinal set to the library itself (0x3e to 0x30 at file offset 17061944).
Missing functions stay null. The next ordinal begins the regular libSystem imports. The
installer checks the staged bytes before ad hoc signing and verifies the signature before
placement. The package payload stays unchanged. This affects all new users of that NVK
library. An application supplying its own implementations of the private entries will no
longer supply them through flat lookup.

Run the regression on macOS from the repository root. The default test builds a small
library with a weak import. To exercise the original hashes, set NVK_TEST_PAYLOAD to
the unmodified driver payload directory containing Library/GPUBundles.

    python3 -m unittest tests.test_nvk_dispatch tests.test_settings_icons tests.test_legacy_nvidia_27

For an end-to-end check, use the first Calendar context menu after a fresh login. Time
from right mouse down to the first layer 101 window owned by DockHelper. Verify the menu
touches the tile, Escape closes it, and a second click works. On the test machine two
individual cold opens took 1.66 s before and 0.98 s after. In eight paired AppKit load
tests, median library load time fell from 327 ms to 5.3 ms.

### Optional AIR lookup changes for RenderBox

The first DockHelper window waits for RenderBox to create Metal pipelines.
Two string searches ran on the rendering thread during that wait. The Beta 11
x86_64 NVMTL plugin checks the same AIR module for up to eight function table
patterns and splits the module into lines to look up GL buffer names.

The offline builder assembles two changes to this exact executable.

* At `[0xcbb12, 0xcbb90)`, `nvmtl_air_reads_function_table` first searches
  for the literal `_function_table` shared by all eight patterns. A possible
  match goes through the original pattern checks.
* At `[0x20875, 0x20964)`, `nvmtl_gl_uniform_index` checks inherited slots
  first. The parser reads the name verbatim from the text. If the expected
  name is absent, the function records that miss in its existing slot cache.
  A literal hit or existing name table still goes through all the original
  reflection, access and range checks.

Other reflection queries still build the name table on demand. The shader
cache identity and buffer initialization are unchanged.

Build with Python 3.10 or later, clang, llvm-objcopy and macOS codesign on an
Intel Mac. Set NVK_TEST_PAYLOAD as above. Use the complete original signed
bundle and a new output directory.

    export NVMTL_TEST_BUNDLE="$NVK_TEST_PAYLOAD/Library/GPUBundles/NVMTLDriver.bundle"
    mkdir -p out
    python3 tools/build/nvmtl_air.py "$NVMTL_TEST_BUNDLE" "$PWD/out/NVMTLDriver.bundle"
    python3 -m unittest tests.test_nvmtl_air tests.test_nvk_dispatch

The installer accepts `--nvmtl-air /absolute/path/to/out/NVMTLDriver.bundle`
on a dry run or install. It requires the same single RTX 3080, macOS build,
driver and ICD as the NVK adjustment. It checks the package Info.plist,
resource seal, staged executable hash and bundle signature. Only the executable
comes from the offline copy. All new users of the plugin see the change.
Omit the option on a later install to restore the package version. Uninstall
restores the originals.

In three runs over 82 vertex and fragment functions in RenderBox's default
library, both versions found one function table user and no GL uniforms.
Median total time for these two lookups across all 82 functions fell from
577 to 61 ms. Measure the first menu separately. Verify DockHelper started
after the click and check its loaded plugin. Record whether the target app
was running and whether screen capture was active during the measurement.

## System Settings icons on the RTX 3080

On build 26B123 the CPU fallback can draw a coloured tile without its symbol. The installer lets
`iconservicesagent` use Metal on a single RTX 3080 (PCI 10de:2206) with the tested NVMTL and NVK
binaries. It checks the original package first, then removes the stock exclusion from the installed
copy of `nvmtl-allow.txt`. It preserves custom rules and linked files on this configuration.

IconServices can still return an old tile after the new policy takes effect. Once the icon agent
is using Metal, run the following from the repository root as the logged-in user.

    clang -fobjc-arc -framework Foundation -framework CoreGraphics tests/native/settings_icons.m -o settings_icons
    ./settings_icons

The test requests 24 pt and 32 pt images at both 1x and 2x regardless of the current display.
Privacy & Security uses some of the same symbols as the sidebar under its own type identifiers.
For example, Network and Local Network have independent entries. A zero foreground count means
the white symbol is missing. A negative count indicates an invalid image or a failed lookup.

For zero counts, `./settings_icons --refresh-blank` asks IconServices to render only the affected
identifiers, sizes and scales again. Recheck with `./settings_icons` in a new process. No cache
removal is needed. Reopen System Settings on the affected display before checking Files and
Folders, Local Network, Bluetooth and FileVault in Privacy & Security, and Firewall in Network.
Moving an open window between displays can reuse an image from the previous scale. Also check
Safari, Maps and FaceTime in the Dock for transparent layered icons.

## Local AI (opt-in)

`--local-ai` also stages Local AI: **[Hackintosh-cuda](https://github.com/GeekAudio/Hackintosh-cuda) by
[GeekAudio](https://github.com/GeekAudio)**, which runs llama.cpp's CUDA backend on the NVIDIA card through the driver's
NVK. It is bundled with his permission and ships as he packaged it (`ai/Hackintosh-cuda-v3.3.0.zip`, with its own
LICENSE). 1401 asks before it passes the flag. The installer only copies the zip and `ai_install.sh` to
`/Library/NullMoth/ai` on the macOS 27 data volume. After macOS 27 starts with the driver, run
`/Library/NullMoth/ai/ai_install.sh` as yourself: it installs for your account and runs a short GPU test.
`--uninstall` removes what was staged; an install in your own Library stays.

`ai_install.sh` is the NVIDIA driver's own Local AI step, unchanged. When the kit is made,
`stage-ai.sh <this package folder> Hackintosh-cuda-v3.3.0.zip` copies the zip into `ai/` and pins its SHA-256 into the
package's `ai_install.sh`; without that pin the installer stages nothing and says so.
