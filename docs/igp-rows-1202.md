# IGP-I2..I5: what was checked offline (12-02)

## I2 WhateverXe 0.8.7 / Graphics 0.4.6 / AMFIAnchor 0.1.2
Downloaded the two release zips from the authors' public release URLs into a scratch folder and hashed them:
- `WhateverXe-0.8.7-RELEASE.zip` sha256 0d4de812...73b9: matches the pin in the instruction. Holds `WhateverXe.kext` (plus a dSYM folder that must not be copied into the EFI).
- `AMFIAnchor-0.1.2-Release.zip` sha256 7c4f416b...b8bd: matches. Holds `AMFIAnchor.kext` only, plus manifest.json, LICENSE.txt, NOTICES.md, LICENSES/.
- **The injector kext is not in that zip** (the instruction marked this UNVERIFIED; it is now answered). The AMFIAnchor README says its bundled `AMFIAnchorInjector.kext` is order 3 in Kernel>Add, "or your own anchor kext", with MinKernel 20.0.0. Where the injector comes from is still unknown: the repo's Injectors/ folder (source, needs a build) or the WhateverXe-Graphics 0.4.6 package (not downloaded: the pkg is a modified-Apple-driver payload that is fetched on the user's Mac only and never read here).
- `mac/Resources/nullmoth-setup.sh` has 27 lines about AMFIPass/XAMFI. The change replaces an auth mechanism, so it is not done blind: the bump of the two pins alone would leave 0.8.7 on the old AMFIPass path that its README says to remove.
Open for the tester or lead: which package carries the injector; run one Tiger/Alder Lake laptop. Not edited.

## I3 Meteor Lake via WTLIntelGfx
Already wired as a pointer (no fetch): `community_gpu.options` returns action "pointer" for the 8 XEGFX_IDS. New arms in `tests/test_igp_links.py`: a 7D55 report gets exactly one pointer and no fetch action; a Tiger Lake id gets none. The pinned manifest row with `default_off` is not added: the owner's rule keeps it out until the developer agrees.

## I4 NootedRed / NootRX link only
- `policy.EXCLUDED_KEXTS` keeps both; `downloads.py` holds no mention of either (arm).
- Kit step: `nullmoth-golden-gate.sh:1295-1310` only keeps kexts that are already enabled in the config's Kernel>Add (it loops the config, sets MaxKernel, and the `gfx_27` list is a keep-list); it never fetches. So naming NootedRed in `v3-kit.json` gfx_27 is not a download path.
- `p1401/mirror.json` still holds 2 NootedRed objects; that is the owner's call (L1). An arm records the count so a change forces this note and the plan row to be updated together.

## I5 routes instead of "unsupported"
Checked per id with the gpu tables: 64A0 Lunar Lake, E20B Battlemage, B080 Panther Lake, 4C8A Rocket Lake are classified and get the "no driver 1401 can offer yet" + basic-display notice; Granite Ridge 13C0 and Raphael 164E get the AMD APU notice. The notices already say basic display works, not "unsupported". Sandy Bridge `0116` is in no table and gets no notice (the legacy/old-CPU path in legacy.py handles that CPU generation). Not changed: the route's wording ("Display works with the test driver; acceleration in progress") rests on community reports with no first-light log of ours, and the instruction says not to promise acceleration without one. Decision for the lead: keep the current honest wording until the first-light line exists.
