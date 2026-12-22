# Offline queue: open plan rows that can move forward with no machine, no owner decision, no field data, no publish

Source: BETA8-MASTER-PLAN.md on 12-02: 610 rows still open. Ranked by what a user feels. Effort is the plan's own letter.

| # | Row | Concrete first step (all in this repo, tests offline) | Effort |
|---|---|---|---|
| 1 | RPL-p1401: Thunderbolt/USB4 note | DONE in this commit: `p1401/thunderbolt.py` finds the controller in the scan's USB controllers (English and Chinese names, ACPI path NHI/TDM/TBDH), `policy.apply` lists a "thunderbolt-usbc-only" note and changes no setting, `tests/test_thunderbolt_note.py` (9 arms, fails without the hook). Real TB3 support stays L and is out of scope. | S |
| 2 | MPL-A9 with A6/A7/A8/A11: "what won't work on this PC" before the build | Table every census "no driver" class (Wi-Fi 818 PCs, Bluetooth 1,053, audio AMD 1022-15E2 and 14F1-1F87, Ethernet YT6801 and real 82574L) against the notes `p1401/unsupported.py` and `p1401/netsupport.py` already write; add the missing sentences with a fixture test each. The Windows screen itself is C# and is not touched. | S-M |
| 3 | MPL-A5, AMD half | CHECKED 12-02, no gap. The pin `p1401/components.json` `amd-vanilla-patches-a174cca8` (laobamac/AMD_Vanilla, sha256 dc147342... re-fetched and matched) already holds the macOS 26 probeBusGated patch (AMD-OSX PR 212's content, plist line 555) and the thread_invoke/thread_dispatch non-monotonic-time patches for Darwin 12.0-26.3 and 26.4+ (the content of the still-open PR 215, plist lines 645 and 675). AppleMCEReporterDisabler is replaced by our own `NullMothMCEOff.kext` (`p1401/own_mce.py`, wired at `p1401/policy.py:828`, `tests/test_own_mce.py`), so the "no sha256" problem no longer exists. | S |
| 4 | SLD-L4real: Apple code only from the user's own disk (audit half) | Inventory every `com.apple.*` bundle named in `kit/v3-kit.json` (AppleRTC at 216-223) and `tools/build/v3_kit.py:38`, and grep kit, tools, p1401 and mac/Resources for OCLP payload names; write `docs/apple-code-audit.md` and a test that lists them. Removing or replacing AppleRTC is the owner's call and is not in this step. | S |
| 5 | CLL-L6: split `mac/Sources/main.swift` | Move one self-contained section at a time into its own file with the anchor-based tests moved first (L11); `mac/build.sh` runs the tests. Heavy-build guard applies on this laptop. | M |

## Left out, and why
- GHD, GHN, GHL, GHF rows (437+ of the 610) belong to gh-triage; CARRIED-OPEN and CARRIED-1401 (C31) rows (25) belong to app-1401; the 12 BUG rows are assigned by BUGS.md.
- B7B and BRD rows, CAR-B7 rows, GPU-G6, IGP-I1, AUD-A3, MAC-M1/M3: need a PC, a Mac, a tester or field logs.
- IGP-I3, RIG-R3, RNV-N7: wait on the owner or an author.
- ROM-S1 (CPU census of 27): needs the macOS 27 kernel and dyld images, which no tracked or backed-up folder here holds.
- CLD rows are in the driver repo, not this one.
- APL-AF4, CLL-L1, MPL-A10 and the other L-sized rows: not first steps.
