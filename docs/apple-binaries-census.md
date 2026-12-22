# Census of Apple-origin binaries in the kit (APL-AF6)

Source of truth: `APPLE_ROUTES` in `tools/build/v3_kit.py`, the kit's `SPEC`, and `python3 tools/build/v3_kit.py scan` run on the
Beta 7 kit (10 hits, 8 distinct items) and on the Beta 5 kit (8 hits). The repo's own `kit/` folder scans at 0 hits.
Every other kext in `SPEC` (a2x_exec_hook, Lilu, NVRM, A2XACPIPlatform, NetArm2x86IOAPIC, efiruntime, efinvram, smbios,
NativeUSBHIDRoute, BlueToolFixup, RealtekBluetoothFirmware) carries a non-Apple identifier and is not Apple code.

Classes: FETCH = fetchable from Apple's installer with `p1401/apple_fetch.py`; KC-ONLY = the code exists only inside
Apple's kernel collections and cannot be relinked; OWN = we ship our own replacement; RECIPE = a patch applied to a base
the user's machine supplies.

| Item | Class | Route | Status |
|---|---|---|---|
| `Kexts/AppleRTC.kext` (+ its executable) | KC-ONLY, so OWN | Intel macOS 26 has no executable on disk; Apple's BootKernelExtensions.kc entry is not relinkable (`p1401/kc_fileset.py`: 0 imports, 0 external relocs, 383 undefined). The kit carries `NMXRTC.kext` (`realmac27/kext/NMXRTC`) and no AppleRTC fetch row | MEASURED. NMXRTC runtime on hardware not yet run |
| `driver/payload/usr/libexec/auxkcload` | FETCH (item `auxkcload`), fallback OWN loader | The user's own macOS 26 or 27 volume, or the installer via the reader | UNVERIFIED that the user's x86_64 volume has it; not yet fetched from the real installer |
| `system/driverkit/dyld_shared_cache_x86_64` | FETCH (item `dyld_shared_cache_x86_64`) | macOS 27 restore image: IPSW > `141-12278-173.dmg` (BuildManifest `Cryptex1,RosettaOS`) > `/System/DriverKit/System/Library/dyld/dyld_shared_cache_x86_64` (the same name also sits under `/System/Library/dyld`; the item selects the DriverKit one) | Apple's copy MEASURED on the mini (26B123): sha256 `8a18186c0b098bc8351c...`, pinned by build. The kit's current file differs (`e54e128a18f0...`); see "The kit's DriverKit cache" |
| `driver/kc/*.delta` (4), `laydown/*.delta` (2) | RECIPE | Applied on the user's machine to the Apple collection they downloaded | The laydown deltas hold 2.4 MB and 151 KB of literal bytes: whether those are Apple code is UNVERIFIED |

## What the laydown deltas carry (measured 12-02, Beta 7 `boot-26B123` and `sys-26B123`)

The deltas are bsdiff patches. Their base is cut from Apple's Kernel Debug Kit for macOS 27.2 (26B123) by the slice lists
`boot-26B123.src` and `sys-26B123.src` (`make-kernel-collections.sh`); the kit's kernel sha256 is 3c931751... Measured with
`tools/build/delta_classify.py` against that complete base (boot 370 of 370 slices, sys 220 of 220), our own built objects given as
`--own`:

- Literal bytes: boot 2,377,340, sys 150,985. None of them repeats any 64-byte run of Apple's base or of our own objects
  (zero runs are 679 bytes in boot). No x86-64 Mach-O header, Apple build stamp or Apple code signature is in the literals.
- Where the unexplained literals land in the collection the patch makes:

| Class | boot bytes | sys bytes | What it is |
|---|---|---|---|
| symbol table | 1,756,371 | 91,077 | derived metadata (link data) |
| other `__LINKEDIT` | 524,790 | 2,308 | derived metadata |
| prelink info plist | 27,861 | 32,193 | derived metadata, built from the kexts' Info.plists |
| chained fixups | 3,312 | 0 | derived metadata |
| string table | 2,483 | 732 | derived metadata |
| headers and load commands | 3,873 | 1,228 | derived metadata |
| stubs and GOT sections (`__BRANCH_GOTS`, `__STUBS`) | 0 | 22,475 | derived from the base's own symbols |
| data sections | 52,375 | 972 | could be Apple data with relocations: AppleThunderboltDPOutAdapter `__const` 30,138; AppleUSBTDM `__const` 21,340; sandbox `__cstring` 737; smbfs and l2tp `__got` in sys |
| code sections | 4,350 | 0 | could be Apple code: sandbox `__text` 4,326; a2xamfiearly 24 (real x86: `push rbp; mov rbp,rsp; call`) |
| kernel `__TEXT` without a section | 1,244 | 0 | unclassified |

Reading: 97.6% of the boot literals (2,318,692 of 2,376,661) and 99.4% of the sys literals (150,013 of 150,985) land in link metadata, plists and stubs derived from Apple's files.

Relaxed re-match (`--relaxed`: rel32 and pointer-like words masked, 32-byte windows, against the same kext's base slice and
against our built objects), measured on the mini against the complete 27.2 KDK base:

| Class | Bytes | Same kext's base | Our objects | Neither |
|---|---|---|---|---|
| boot code (sandbox `__text` 4,326, a2xamfiearly `__text` 24) | 4,350 | 0 | 0 | 4,350 (no base slice for either entry: UNKNOWN) |
| boot data (AppleThunderboltDPOutAdapter `__const` 30,138; AppleUSBTDM `__const` 21,340; sandbox `__cstring` 737; IORDMAFamily `__got` 145; a2xamfiearly `__cstring` 15) | 52,375 | 0 | 0 | 52,375 |
| sys data (smbfs `__data` 775, l2tp `__got` 130, smbfs `__got` 67) | 972 | 0 | 0 | 972 |
| sys code | 0 | | | |

No byte of the code or data literals matches Apple's code with relocations applied.

Where the sandbox and a2xamfiearly code comes from: both are OUR stand-in kexts, not Apple's. Apple's Kernel Debug Kit does ship an x86 Sandbox binary for
27.2 (`__text` 0x54800), but the manifest lays in only its Info.plist, because the boot collection replaces it with our
permissive Sandbox kext (source `source/sandbox/sandbox.c`, `build.sh`, BSD-3), A2XAMFIEarly, and codeless BusPowerLib and
EFINVRAMLib, put into the collection by the delta from our stand-in folder (`/Users/Shared/k/A44` when the collections were
rebuilt). The 4,326 bytes of sandbox `__text` are that stand-in's code. Open: A2XAMFIEarly's source is not in this repository;
its built kext must be given to `--own` for a verdict. To get one for the sandbox: build `source/sandbox/build.sh` (the
collection's version is the older 0x287f-byte build, so expect a partial match only) and give the built binary as `--own`.

Rename question for the owner (nothing was changed): our two stand-ins carry bundle ids in Apple's namespace,
`com.apple.security.sandbox` and `com.apple.security.a2xamfiearly`. The Sandbox id has to stay, because Apple's own
Quarantine, AppleSystemPolicy and EndpointSecurity kexts link to that bundle by name; the a2xamfiearly id is ours to choose. If either is ever shipped as a bundle, both make
the gate's `com.apple.` check see our code as Apple's, so they would need an `OWN_REBUILD` entry or a rename. Today they travel inside the delta only.

Verdicts so far (stand-in kexts found on the mini in `scratch/laydown/k4/`; `--compare` and `--prove-fixups` runs):

- a2xamfiearly: OURS, proven. Against k4's A2XAMFIEarly the collection's `__text` is 43 of 43 bytes equal and `__cstring` 48 of 48;
  `__data` is 185 of 200, the 15 differing bytes being pointer slots.
- sandbox: OURS, proven. The laid-in build is `scratch/drv27/sandbox27-b4/out/Sandbox.kext` on the mini: `__text` 6,258 of 6,258
  bytes size-equal and 6,257 equal; `__TEXT,__const` 78 of 78; `__cstring` 2,639 of 2,639; `__got` 24 of 24; `__DATA` `__const`,
  `__data` and `__common` 87 to 93% (the differing bytes are pointer slots). An earlier comparison against the k4 build differed
  (6,809 B text, 8% equal) because k4 is another revision. Source: the build folder `sandbox27-b4`; the repository commit it came from
  is not recorded there. Likely `source/sandbox` at 6f8a9e3 (Beta 4); to confirm, build that commit with `source/sandbox/build.sh`
  and compare its `__text` with `sandbox27-b4`'s (a mismatch means the repo source has moved on since).
- boot data runs (`--prove-fixups __DATA`, fixed walker): PROVEN relocated pointer tables (derived). 6,435 aligned words in 35 runs
  (AppleThunderboltDPOutAdapter and AppleUSBTDM `__const` among them); 6,419 sit on walked fixup chains (401,460 pointers walked,
  0 chains cut), 16 are zero, none is a stray non-zero word; the targets land 1,182 in the same kext and 5,237 in other entries
  (superclass vtables and kernel symbols), none in no entry. An earlier run missed 5,470 of these words because of a stride bug in
  `p1401/kc_fileset.py` (the "next" field counts single bytes in the x86_64 kernel-cache format, not 4-byte units); fixed with
  planted-chain arms. Pointer counts quoted before the fix were low: NMXAudio in the auxiliary collection is 2,402 pointers (1,293 own
  level, 1,109 into other collections), not 247; AppleRTC in Apple's boot collection is 663 pointers (44 into itself, 619 into other
  entries), not 117 (recounted with `python3 -m p1401.kc_fileset <BootKernelExtensions.kc> com.apple.driver.AppleRTC`). No verdict changed: relinkability rests on
  0 imports, 0 external relocations and the undefined-symbol counts, not on pointer counts.
- sys data runs (972 B: smbfs `__data`/`__got`, l2tp `__got`): PROVEN relocated pointer tables (derived). All 120 words are on walked
  chains (148,977 pointers walked, 0 cut; entry tables in 110 of 110 entries); the collection's own cache level is 1. Targets: 96 in the
  same kext, 1 in another entry, and 23 at cache level 0, which land in a boot-collection entry (23 of 23, none in no entry; resolved
  against the made boot collection, 757 segments). The made boot collection is the real one: written by `--write-made` it is
  64,995,328 bytes with sha256 e8aadd47..., the same as the test PC's live boot collection.

## Verdict: the laydown deltas carry no Apple code (closed 12-02)

Both deltas (`boot-26B123`, `sys-26B123`) were measured against their complete base (the Kernel Debug Kit, boot 370 of 370 slices,
sys 220 of 220). Their literal bytes (boot 2,377,340, sys 150,985) are:

1. link metadata derived from Apple's files: symbol and string tables, the prelink plist, chained fixups, headers, stubs, and
   `__LINKEDIT` data (97.6% of the boot literals, 99.4% of the sys literals);
2. relocated pointer tables, proven from the collection's own fixup chains (boot 6,419 words, sys 120 words, every target in a valid
   entry);
3. our own stand-in kexts: sandbox (the build `sandbox27-b4`, 6,257 of 6,258 `__text` bytes equal) and A2XAMFIEarly (43 of 43
   `__text` bytes equal).

None of the literals repeats a 64-byte run of Apple's base, none carries an x86-64 Mach-O header, Apple build stamp or Apple code
signature, and the code and data sections were matched with relocations masked. The patches therefore carry no Apple code; the
Apple bytes of the collections come from the user's own kit.

Open items, stated plainly:
- The kit's base is downloaded from the dortania KdkSupportPkg mirror, a third-party rehost of Apple's Kernel Debug Kit. The owner
  decided to keep it for now. It is the one route in the laydown that does not come from Apple.
- The symbol, string and `__LINKEDIT` classes (about 2.3 MB) are classified by where they sit in the collection, not by content;
  the 1,244 kernel `__TEXT` bytes without a section were not classified. Neither was found to be Apple code, and neither was proven
  not to be.
- The comparison of the sandbox build to the repository source commit (probably 6f8a9e3) is not done.

Not checked: instruction forms outside rel32, `ff 15/25` and REX-prefixed RIP-relative operands; the kernel `__TEXT` bytes (1,244).

## What the test enforces

`tests/test_apple_census.py`: every hit of `apple_code_scan` on a kit must resolve to an `APPLE_ROUTES` key
(`v3_kit.route_key`); an Apple item with no route fails (planted control: a `com.apple.*` bundle no route names). This doc
must name every `APPLE_ROUTES` key. A new Apple binary in the kit needs a route, a proof line and a row here.

## Not checked

- No fetch of auxkcload was run against the real installer; the DriverKit cache was located by hand on the mini (see below), the tool run is still owed.
- The delta literal bytes were not opened beyond the gate's heuristics.

## The kit's DriverKit cache (opened 12-02)

Route: the restore image (IPSW) member `141-12278-173.dmg` is the Rosetta cryptex (BuildManifest `Cryptex1,RosettaOS`, the image the lay-down already reads as ROSDMG). It holds the DriverKit cache `/System/DriverKit/System/Library/dyld/dyld_shared_cache_x86_64` and the system cache `/System/Library/dyld/dyld_shared_cache_x86_64{,.01-.06}`. The `os.dmg` holds no dyld caches. The reader now selects the DriverKit path (`ITEMS[...]["within"]`) and, for the pinned image name, refuses a file whose sha256 does not start with `8a18186c0b098bc8351c`.

What the kit's copy is (MEASURED on the mini, 12-02, `tools/build/dsc_header.py`): Apple's own cache plus a tiny patch plus our re-signature. Apple's file (full sha256 `8a18186c0b098bc8351c9a47b5cda0ddc4f10938766af454a1419dc04ac454d7`) and the kit's (`e54e128a18f00da4...`, 27,557,888 B) have the SAME uuid `8e799d4ef60b3cf8ae62f8311c1bd3b0`, the same 4 mappings and the same 65 dylibs at the same addresses. They differ only in the code signature (65,536 B in Apple's, 229,376 B in the kit's, so the kit file is 163,840 B longer) and 10 bytes before it: the signature size field in the header and 8 single body bytes (first six at 0-based offsets 148103, 149787, 149832, 150021, 150078, 150108 from the `cmp -l` list, two more not yet listed). So the Beta 7 kit ships Apple code with a patch: that is an Apple binary in our package, and it is a defect against the sourcing rule.

Beta 8 route: fetch Apple's file from the IPSW (pinned by full sha256), apply our patch as a recipe on the user's machine, re-sign, and ship only the recipe (`kit/system/driverkit/dsc-recipe.json`; the kit's `driverkit/dyld_shared_cache_x86_64` file and its `install-system.sh` line 225 are to be replaced by fetch + `tools/build/dsc_patch.py apply`). `tools/build/dsc_patch.py make <apple> <kit> <recipe.json>` writes a recipe (offset, old byte, new byte, owning dylib, base sha256); `apply <recipe> <apple> <out>` checks the base sha256 and EVERY old byte before writing anything, patches a copy, re-signs, and refuses (writing nothing) on any mismatch.

What the patch is (MEASURED on the mini with `make`, read here from the kit's bytes): 8 single bytes, all in `/System/DriverKit/usr/lib/system/libdyld.dylib`, each +8 (0x28->0x30, 0x50->0x58, 0x48->0x50, 0x18->0x20, 0x20->0x28, 0x30->0x38, 0x38->0x40, 0x40->0x48) at file offsets 0x24287, 0x2491b, 0x24948, 0x24a05, 0x24a3e, 0x24a5c, 0x24a74, 0x24a89. Each is the low byte of a 32-bit displacement in a libdyld thunk of the form `mov (%rdi),%rax; mov DISP(%rax),%rax; jmp *%rax` (or `jmp *DISP(%rax)`): a C++ virtual call through the vtable of the object libdyld reaches dyld through. The patched thunks are exactly the ones whose slot is 0x420 to 0x458 after the patch (0x418 to 0x450 before); the 74 neighbouring thunks (slots up to 0x400) are untouched. So the patch moves 8 consecutive vtable slots up by one entry. INFERENCE, not measured: libdyld is being matched to a dyld whose vtable has one more method inserted at slot 0x418; the memory note that 26's DriverKit runtime sits under 27 points the same way, but which dyld binary the patch targets is not established.

The signature (MEASURED): the kit's is ad-hoc, sha256, 4 KiB pages, CodeDirectory v2.4 (213,696 bytes, 6,672 code slots + 2 special slots), identifier `com.apple.dyld.cache.x86_64.development`, an empty requirements blob and an empty CMS wrapper, padded to 16 KiB (229,376 bytes). `codesign -s -` does NOT reproduce it (it adds a 120-byte scatter table; 213,816 bytes). `tools/build/dsc_sign.py` writes the signature ourselves and `check` on the kit's own file reports it byte-identical to the recomputed one (so does signing the kit's body with Apple's smaller header size field). The header's signature-size field is page 0 of what is hashed, so it is set before hashing.

Reader note: the first IPSW run skipped `141-12278-173.dmg`. The reader now reads `BuildManifest.plist`, puts the member named for the item's cryptex (`Cryptex1,RosettaOS`) first, and still tries every other `.dmg` member.

## Patch files cleared

`OWN_DELTAS` in `tools/build/v3_kit.py` lists the six patch files the kit carries. Each was measured against the exact base the
installer applies it to:

- `driver/kc/boot-update.delta` and `driver/kc/boot-from-b3.delta` turn the Beta 6 and Beta 3 boot collections into the
  current one (both outputs have the same sha256, e8aadd47..., the collection a Beta 7 machine runs). Their literal bytes
  (3,501 and 3,743) all land in the sandbox kext. Matched against our own Sandbox build (sandbox27-b4) section by section:
  every `__cstring` byte is equal, every `__text` byte is equal except 280 and 295 bytes, and each of those sits in a
  4-byte field that is zero in the unlinked build (a call or data displacement filled at link time). The remaining 21 and 57
  bytes are `__LINKEDIT` link data.
- `driver/kc/system-update.delta` and `driver/kc/system-from-b3.delta` carry 0 literal bytes.
- `laydown/boot-26B123.delta` and `laydown/sys-26B123.delta`: see the verdict above.

Not checked: which instruction each link-time field belongs to; the 21 and 57 `__LINKEDIT` bytes were classified by where they
sit, not by content.

## How the cache reaches a PC now (wired 12-02)

- The kit manifest (`tools/build/v3_kit.py make`) carries an `apple_fetch` row of kind `file` for `dyld_shared_cache_x86_64`: Apple's source, the pinned base sha256 and the recipe path. The package holds no copy of the file; the recipe ships in the system package (`kit/system/driverkit/dsc-recipe.json`).
- The app's fetch step (`p1401/v3_macos27.fetch_missing`) fetches Apple's file from the macOS 27 restore image into a staging folder (`NMX_APPLE_IPSW` names a restore image already on the disk), applies the recipe (`p1401/dsc_patch.py`, which checks the base and every old byte first, then signs with `p1401/dsc_sign.py`) and writes the result to `NMX_APPLE_FETCHED/dyld_shared_cache_x86_64`. A refused row leaves nothing there and stops the build: this file has no stand-in.
- `kit/system/install-system.sh` takes the file from `NMX_APPLE_FETCHED` (the setting the kext rows already use) and stops with a plain message, changing nothing, if it is missing.
- Not wired: the shell-only Golden Gate path does not read `apple_fetch` rows at all (as before for kexts); it passes the environment on to the installer, so `NMX_APPLE_FETCHED` must be set by whoever runs it until that path fetches too.
