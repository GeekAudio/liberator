## RET-S7 — Intel I225-V / I226-V (2.5 GbE): a kext route is already pinned; the open point is the kext source
(Sources. Disk: our trees, as cited. Web, unverified by me: the earlier draft's GitHub API reads (release digest, source
SPDX header `GPL-2.0` in `AppleIGC/igc/*.c`, "no LICENSE file", upstream issues 35/36/43, the kext header's list of
other igc ids), made before the rule was restated; they are marked "web" below. The team-lead verified on the mini that
the pinned v1.9 zip has sha256 3398c5cf...9466 and an Info.plist matching exactly 0x125b/125c/125d/15f2/15f3/15f8/3102.)
- **Goal / done when:** every I225/I226 id the build selects a kext for is proven by a unit test, the licence row is
  true, and the 995 reports (432 I225-V, 562 I226-V, from the triage census) are split into "no kext chosen" and
  "kext chosen, still failing".
- **Where:** `upstream/OpCore-Simplify/Scripts/datasets/pci_data.py:705-714` (`IntelI22XIDs`, comment "AppleIGC.kext":
  8086-3102, 125B, 125C, 125D, 15F2, 15F3, 15F8) and `kext_maestro.py:289-290` (any of those ids adds AppleIGC, no macOS
  version test). `kext_data.py:445-452` describes it as "Intel 2.5G Ethernet(i225/i226)". `p1401/components.json:567-585`
  pins `appleigc-v1.9` (author SongXiaoXi, tier T2, size 36217, sha256
  `3398c5cf609b26be9485445c4f10fe2ef2c43554db1c25f406d8bc955c399466`, `darwin_min`/`darwin_max` null).
  `p1401/licenses.json:342-346`: licence "none", grandfathered. `p1401/mirror.json:221-230` has the release and asset
  list entries. `coverage/DRIVER-SOURCING-POLICY.md:36` names it as a no-licence-file repo, so it is T2 (downloaded from
  the author on the user's machine, never shipped by us). `tests/test_probe_report.py:29` already uses a 0x15f3 device.
  No `docs/newstack-status-1202.tsv` row and no plan row exists for it.
- **Get:** nothing new. The pinned asset above is the route. Mini-verified 12-02 by team-lead: the pinned v1.9 `AppleIGC.kext.zip` downloaded
  with sha256 3398c5cf...9466, equal to `components.json:576`, and its Info.plist IOKitPersonalities match exactly
  8086:125b/125c/125d/15f2/15f3/15f8/3102. Licence: owner to choose / unverified. The zip carries no source, so the
  GPL-2.0 header could not be checked on the shipped asset; the only evidence for it is the web read of the repo
  (the `licenses.json` entry was changed to GPL-2.0 on that evidence, commit cfba8f1; revert or confirm with the owner).
  Other igc-family ids (for example I225-K, I225-IT, I221-V) are not in `IntelI22XIDs`; whether the kext would take them
  is UNVERIFIED. Kext source choice (keep the author's release, or a different build): **owner to choose.**
- **Open points (web, unverified):** (a) ids the kext's own header defines but the plist does not match: 15F7, 3100, 3101,
  5502, 5503, 0D9F, 125E, 125F, 15FD (from the web read of `igc_hw.h`); (b) upstream issues report kernel panics on
  Tahoe for v1.8/v1.9 on I226-V (issues 35, 43, M_PKTHDR assertion) and an I225-V failure on Tahoe (36), all web, not
  reproduced; (c) kext source: keep the author's release or another: owner to choose.
- **Done in this item:** `licenses.json` AppleIGC is now GPL-2.0 / copyleft (evidence: the SPDX header, web-read), the
  `components.json` row and NOTICE.md row say GPL-2.0, and `tests/test_licenses.py::test_appleigc_is_gpl_not_none`
  fails on "none" (checked against the old file). Copyleft means no copy is hosted without source; the kext stays T2,
  fetched from the author, and `mirror.json` holds only its release metadata.
- **Steps:**
  1. Add `tests/test_ethernet_igc.py`: each of the seven ids selects AppleIGC; an unrelated NIC id selects nothing.
  2. Pin test: the `components.json` row equals the sha256 and size above.
  3. Census: split the I225-V/I226-V reports by whether AppleIGC was in the EFI kext list; until then 995 is a mixed count.
  4. Licence row: done (see above). Offer of source for a GPL binary is only needed if we ever host it; we do not.
  5. If the "still failing" group is large, a notice for it, wording after the owner picks the source.
- **Prove:** offline: the unit tests above (selection positive and negative, pin equality); a plist lint that the
  downloaded kext's `IOPCIMatch` equals `IntelI22XIDs` once someone has the asset (not done here). On hardware (PC with an
  I226-V, macOS 26 or 27, not run by me): `kextstat | grep -i igc` and `ifconfig` show the interface up.
- **Risk / rollback:** tests and census are additive. Whether this kext is stable on macOS 26/27 is UNVERIFIED from disk;
  the field reports behind the 995 count are the evidence to read first. Rollback = remove the test or notice.
- **Effort:** S (tests), M with census split and notice. **Depends on:** RET-S3 (census).
