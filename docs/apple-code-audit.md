# Apple-code audit of the Beta 7 kit and the 1401 download paths

Method: `python3 tools/build/v3_kit.py scan <kit folder>` run read-only on the released Beta 7 kit (`v3-kit`), plus a grep of
the repo for OCLP, PatcherSupportPkg and MetallibSupportPkg fetches. Nothing was changed or installed.

## Beta 7 kit: 10 hits, exit 1

| # | Path in the kit | What the gate says | What it is | Beta 8 action |
|---|---|---|---|---|
| 1 | `Kexts/AppleRTC.kext` | bundle id `com.apple.driver.AppleRTC` | Apple's real-time-clock kext, a binary | Replace with our `NMXRTC.kext` (build it with `realmac27/kext/NMXRTC/build.sh`; `make` carries it from `NMX_OWN_RTC=<built folder>` or from `realmac27/kext/NMXRTC/out`, and warns when there is none). Apple's copy is neither carried nor fetched: on Intel macOS 26 its code exists only inside BootKernelExtensions.kc and the entry is not relinkable (`p1401/kc_fileset.py`); `make` already refuses a kit without it (`tools/build/v3_kit.py:351-361`, test `test_a_reference_with_apples_rtc_makes_no_kit_and_leaves_nothing_behind`) |
| 2 | `Kexts/AppleRTC.kext/Contents/MacOS/AppleRTC` | Mach-O signed `com.apple.driver.AppleRTC` | the same file's executable | same as 1 |
| 3 | `driver/payload/usr/libexec/auxkcload` | Mach-O signed `com.apple.kernelmanagement.auxkcload` | Apple's tool that loads an auxiliary kernel collection | Not ours. Find where the driver package copies it from and fetch it from the user's own macOS at install time, or drop the copy; needs the driver repo, not this one |
| 4 | `system/driverkit/dyld_shared_cache_x86_64` | Apple dyld shared cache | Apple's | Same: take it from the user's macOS or Apple's own download at install; never ship |
| 5-6 | `driver/kc/boot-update.delta`, `driver/kc/boot-from-b3.delta` | bsdiff patch of an Apple file (about 3.5 KB literal bytes each) | recipe against Apple's boot kernel collection | Recipes need the user's Apple base to apply; literal bytes are small. Decide with the owner whether a recipe counts as Apple code; add an `OWN_DELTAS` clearance only on that decision |
| 7-8 | `driver/kc/system-from-b3.delta`, `driver/kc/system-update.delta` | bsdiff patch, 0 literal bytes | same | same |
| 9-10 | `laydown/boot-26B123.delta`, `laydown/sys-26B123.delta` | bsdiff patch, 2.4 MB and 151 KB of literal bytes | same, but with a large literal part | Largest risk of the deltas: 2.4 MB of new bytes against Apple's base may contain Apple's own code. Needs a content check (not done here) before Beta 8 ships it |

Hits 1 and 2 are the same bundle, so the kit has 8 distinct things to resolve, not 10. Only AppleRTC is already fixed in
the build tooling.

## OCLP and support-package fetches

- `PatcherSupportPkg` and `MetallibSupportPkg` are never fetched: `p1401/policy.py:141` (`T4_PACKAGES`), `NOTICE.md:134`, and
  `tests/test_no_apple_rehost.py` fails if either URL appears.
- Three OCLP `payloads/Kexts/Wifi/*` URLs sit in `upstream/OpCore-Simplify/Scripts/datasets/kext_data.py:194,216,259`
  (AirPortAtheros40, AirPortBrcmNIC, corecaptureElCap). Those are Apple kexts repackaged by OCLP, so they are Apple code
  rehosted by a third party. Whether the build ever selects them was not traced here. The gate does not cover fetches, only
  folders: add a test that no URL under `payloads/Kexts/Wifi/` (other than IOSkywalkFamily, which `tests/test_licenses.py:53`
  already names) is reachable from `p1401`.
- `mac/Resources/nullmoth-setup.sh:261` fetches AMFIPass-v1.4.1 from OCLP's `payloads/Kexts/Acidanthera/`, pinned by
  SHA-256. That is Acidanthera code (BSD-3), not Apple's; the only concern is that the file lives in OCLP's repo.

## Follow-up 1: what produces the kit's auxkcload and dyld cache

Neither file is produced by `tools/build/v3_kit.py` or anything else in this repo. `make` only copies the kexts its SPEC names, and
`package` copies a folder it is handed (`tools/build/v3_kit.py:473-487`, which scans the folder and refuses Apple code, so the
two files entered the Beta 7 kit by a path that predates or bypasses that gate). The repo only consumes them:
- `auxkcload`: `kit/driver_test/install-igpu.sh:96-97,204-205` takes it from `driver/payload/` in the kit and dies if it is
  absent. No fallback to the user's own copy.
- `dyld_shared_cache_x86_64` (27.5 MB): `kit/system/install-system.sh:225` installs it from the kit's `driverkit/` folder into
  `/System/DriverKit`. No fallback.
A "build from the user's own Apple files" path exists for a nearby case only: `kit/driver_apple/install-apple.sh:96-100` reads
the Tahoe Intel shared cache from the user's own Mac, and `kit/laydown/lay-down-27.sh:700-708` uses the Rosetta image's
cache on the user's volume. Neither produces the DriverKit cache or the loader. Where the two files are made lives in the
driver or package build, not here (not found).

## Follow-up 2: can a build reach the three OCLP Wi-Fi payload URLs?

Yes, two of three, with no override found. `upstream/OpCore-Simplify/Scripts/kext_maestro.py:277-279` selects
`corecaptureElCap` and, for macOS 25 and later, `AirPortAtheros40-Tahoe` for Atheros PCI ids in `pci_data.AtherosWiFiIDs[:8]`;
`:218` selects `AirPortBrcmNIC-Tahoe` for the Broadcom case. Their URLs are the OCLP `payloads/Kexts/Wifi/` ones
(`kext_data.py:194,216,259`). In `p1401` the names appear only in `continuity.py:19,22`, with no URL override in
`mirror.json`, `components.json` or `policy.py`; the T4 block (`policy.py:141-149`) matches the package names
PatcherSupportPkg and MetallibSupportPkg, not OCLP payload URLs. So a PC with such a card fetches Apple kexts rehosted by OCLP.
Not run: no build was executed to confirm the download actually happens.

## Not checked

- Contents of the bsdiff literal bytes beyond the gate's Mach-O and build-stamp heuristics.
- The driver repo's own package folders (only the kit's copies were scanned).
- Whether the three OCLP Wi-Fi payloads are reachable from a real build.
