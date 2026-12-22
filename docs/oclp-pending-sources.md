# Where Apple ships the kexts still fetched from OCLP's payloads folder

These seven names are `policy.OCLP_PAYLOAD_PENDING`: Apple binaries that `kext_data.py` still fetches from OpenCore
Legacy Patcher's source tree. Nothing was downloaded to write this page. "Apple release" and "path" come from the
component names and public knowledge of those macOS releases, not from reading a payload or an installer, so every row
is UNVERIFIED until it is checked against a real Apple volume or an InstallAssistant image.

Routes (decision of 2026-12-02: Apple's code comes from Apple, on the user's machine, never shipped or rehosted):
- OWN-DISK: a mounted, Apple-sealed volume of the right macOS on the user's Mac (`p1401/apple_volume.py`, `p1401/apple_payload.py`
  already resolve a file list against one; `COMPONENTS` there has only three entries today and no OCLP-folder kext other than the
  Broadcom legacy Wi-Fi one).
- AF: Apple's own installer for that release, read from Apple's software-update catalog (`p1401/fullinstaller.py`
  `parse_catalog`/`choose`/`fetch`/`verify_xar`; the lane is `research-1202/instructions/APPLE-FROM-APPLE.md`). Caveat found in
  the code: `CATALOGS` there has entries for macOS 26 and 15 only (`fullinstaller.py:31-32`); both catalog URLs index older
  releases too, but `choose(products, major)` and `latest(major)` have never been used for 10.11 to 13, so older majors are
  untested.

| Kext (OCLP file) | Apple release that has it | Path inside that release | Needed for | Route |
|---|---|---|---|---|
| IOSkywalkFamily (v1.2.0) | macOS 14 Sonoma (the copy OCLP restores on 15 and 26; the family exists on 12+, the newer one broke third-party Wi-Fi) | `/System/Library/Extensions/IOSkywalkFamily.kext` (on 11+ also inside the boot kernel collection) | Intel (AirportItlwm) and Broadcom Wi-Fi on macOS 26 with the IOSkywalkFamily downgrade; `efi_rules.json:295` | OWN-DISK if the user still has a macOS 14 volume; otherwise AF with a macOS 14 installer. Hardest case: macOS 26 itself ships a newer one, and a Mac that never ran 14 has no local copy |
| IO80211FamilyLegacy (v1.0.0) | macOS 12 Monterey and 13 Ventura (the last releases carrying it; the repo's own note says 13, `apple_payload.py` `broadcom-wifi-legacy` major 13) | `/System/Library/Extensions/IO80211FamilyLegacy.kext` with plug-ins `AirPortBrcm4360`, `AirPortBrcm4331`, `AirPortBrcmNIC`, `AirPortBrcm43224` | BCM4360/4331/43224 Wi-Fi on macOS 14 and later | OWN-DISK (already planned: `apple_payload.COMPONENTS["broadcom-wifi-legacy"]`, `docs/REAL-MAC-WIFI-27.md:34`). AF as fallback with a macOS 13 installer |
| IO80211ElCap (v2.0.1) | OS X 10.11 El Capitan | `/System/Library/Extensions/IO80211Family.kext` | Atheros and some Broadcom cards on macOS 12 and later (OCLP's old-Wi-Fi stack) | AF only in practice (almost no Mac still has a 10.11 volume). Apple's catalog lists 10.11 products, but the downloader has never been run for it |
| CatalinaBCM5701Ethernet (v1.0.2) | macOS 10.15 Catalina | `/System/Library/Extensions/IONetworkingFamily.kext/Contents/PlugIns/AppleBCM5701Ethernet.kext` | Broadcom BCM5701-family Ethernet on Big Sur and later | OWN-DISK if a Catalina volume exists, else AF with a Catalina installer. Few users: confirm any 1401 build selects it |
| AppleIntelCPUPowerManagement (v1.0.0) | macOS 10.15 Catalina and earlier (dropped for older Intel CPUs in 11) | `/System/Library/Extensions/AppleIntelCPUPowerManagement.kext` | CPU power management on very old Intel CPUs | Same as above |
| AppleIntelCPUPowerManagementClient (v1.0.0) | same release as the line above | `/System/Library/Extensions/AppleIntelCPUPowerManagementClient.kext` | same | same |
| ASPP-Override (v1.0.1) | NOT an Apple release as far as the name shows: OCLP's own kext that overrides Apple's `ASPP` policy kext | n/a | Real Macs running OCLP-patched macOS | Licence unclear (GitHub reports the OCLP repo licence as NOASSERTION, custom): treat as T4 until read. Also run `tools/build/v3_kit.py scan` on the unpacked zip to see whether it holds Apple code |

## Facts read on real Macs (12-02, by team-lead)

- `IOSkywalkFamily.kext` is present in `/System/Library/Extensions` on macOS 27.0 (the laptop) and on macOS 26.5.1 (the mini).
  `IO80211FamilyLegacy.kext` is present on neither.
- Constraint that follows: if OCLP's payload is deliberately the macOS 14 copy of IOSkywalkFamily (the newer ones are what the
  downgrade replaces), the running system's own copy cannot stand in for it. The OWN-DISK route for IOSkywalkFamily therefore
  only works from an older volume, never from the Mac that is being fixed. Likewise IO80211FamilyLegacy cannot come from
  the running macOS 26 or 27.
- ASPP-Override: OCLP `payloads/Kexts/Misc/ASPP-Override-v1.0.1.zip`. GitHub reports the OCLP repository licence as NOASSERTION
  (custom). Licence unclear: treat as T4 until the licence text has been read.

## Reading of the table

- Four of the six real Apple kexts (IO80211FamilyLegacy, CatalinaBCM5701Ethernet, the two CPU power kexts) have an OWN-DISK route only
  on Macs that kept an old volume, and an AF route that depends on `fullinstaller.py` working for older majors. That is untested.
- IOSkywalkFamily is the one that matters for users: every Intel Wi-Fi build on macOS 26 selects it
  (`kext_maestro.py:216,275,288`, including the `AirportItlwm` case for macOS 14 and later). A route for it needs a macOS 14 source, which most
  PCs have no copy of, so AF with a macOS 14 installer is the only general route. It is also the same file for every user, so one
  download per PC is all it needs.
- Nothing here should be refused in `t4_refusal` until the route above exists for that kext, otherwise the build loses a working
  driver (the reason `OCLP_PAYLOAD_PENDING` exists).

## Next steps that need a download or a Mac (not done)

1. Run `fullinstaller.choose` against the live catalog for macOS 14, 13 and 10.15 and see whether an installer product exists.
2. On a Mac with a macOS 14 volume, list `IOSkywalkFamily.kext` and compare its version with OCLP's `v1.2.0`.
3. Confirm the Apple release and path of each row against a real volume; replace "UNVERIFIED" by the measured value.
