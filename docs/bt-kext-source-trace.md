# Source trace: BlueToolFixup 2.7.7 and RealtekBluetoothFirmware 1.0.4 in the macOS 27 kit

Read-only search of the working folders and the private bring-up notes of 12-02. Nothing was built, run or changed.
Both kexts are GPL-2.0 projects (BrcmPatchRAM; the Realtek loader's own SPDX header), and the macOS 27 kit carries our
own builds of them, so the source for those exact binaries must be offered with the kit.

## Result: the source tree for either binary is NOT in any folder searched

| | BlueToolFixup 2.7.7 | RealtekBluetoothFirmware 1.0.4 |
|---|---|---|
| Binary read | a backup copy of the macOS 27 kit: `Kexts/BlueToolFixup.kext`, CFBundleVersion 2.7.7, id as.acidanthera.BlueToolFixup, executable sha256 starts `ef40bcca684bb63e` | same kit: CFBundleVersion 1.0.4, id org.thegwchr.RealtekBluetoothFirmware, executable sha256 starts `973e161aedc85613` |
| Where the source is said to be | a build host's `nvmtl-build/bt27/` (`sdk/build_btlfx.sh`), per the 11-08 notes | the same `nvmtl-build/bt27/rtkbt/` |
| Searched here | `~/Work` to depth 7 for BlueToolFixup/BrcmPatchRAM sources, `build_btlfx.sh`, `rtkbt`, `bt27*`: only the OpCore-Simplify copy of prebuilt kexts under `1401/upstream/` (binaries, no source) | same: no source, no build script |
| Not searched | the build host itself and the archive disks (shared machines, outside this task) | same |
| Git commit | none found; nothing here is a git checkout of it | none found |
| Diff from upstream 2.7.2 (files and lines) | cannot be computed without the tree. What the notes say changed (all binary-level patches inside BlueToolFixup, from the 11-08 notes) is listed below | cannot be computed |

## BlueToolFixup, what the notes say each version changed
- Base: rebuilt "from BrcmPatchRAM master (2.7.3 source)". Upstream's newest tag is 2.7.2 and Dortania's build is 2.7.3
  (`p1401/components.json:947-960`), so the base is a master snapshot after 2.7.2; its commit is not recorded in the notes.
- 2.7.4: the redirected path for BlueTool's skip-firmware-update check now points at `SystemVersion.plist`, because the old
  target (`boot.efi`) does not exist on macOS 27. The kext binary still contains `/System/Library/CoreServices/SystemVersion.plist`.
- 2.7.5: an exact-build x86 patch that skips the Set Event Mask Page 2 failure branch; boot-arg `-btlfxnoem2` turns it off.
- 2.7.6: patched the wrong path (superseded).
- 2.7.7: makes bluetoothd's own-address selection always copy entry 0 (public); boot-arg `-btlfxnopubscan` turns it off; adds a
  syslog line per patched page. Boot-args present in the kext binary: `-btlfxoff -btlfxdbg -btlfxbeta -btlfxboardid
  -btlfxallowanyaddr -btlfxnvramcheck -btlfxnoem2 -btlfxnopubscan`.
- Reference binary for the 2.7.3 stage kept in a bring-up backup: CFBundleVersion 2.7.3, sha256 starts `6da8e36d9c2d4d96`
  (that one is what a byte diff against 2.7.7 can start from, without the source).

## Kit manifest values (read, not the notes' claim)
`kit/v3-kit.json:256-263`: BlueToolFixup `min_kernel` is `21.0.0`, `max_kernel` empty. A MinKernel of 27.0.0 appears only as
a per-entry value in the OpenCore config used by tests (`tests/test_v3_macos27.py:90`), not in the kit manifest or in the
kext's Info.plist, so it is not a property of the kext build.

## RealtekBluetoothFirmware
- Upstream: thegwchr (account gone). The notes call the studio's earlier binary "1.0.2, pristine build" (id 6964aae7).
- 1.0.3: adds a reset step (vendor command 0xfc66, 200 ms, re-read) before the firmware upload, and sets a "USB Product Name".
- 1.0.4: drops that product-name property (the name-only change); loader selection otherwise as 1.0.3.
- The 1.0.4 executable still contains the string `1.0.2`, so its internal version text was not updated.
- Licence header: GPL-2.0-or-later (`NOTICE.md:49`). No upstream tag exists to diff against.

## What the owner needs to decide, and what would close the gap
1. Fetch the two source trees from the build host (read-only copy) into a private repo; record the commit of the
   BrcmPatchRAM master snapshot used. Then the diffs against 2.7.2 and against the thegwchr tree can be produced in one command each.
2. Either publish those trees (or patches against the tagged upstream) with the kit, or stop shipping our builds and rely on the fetched
   2.7.3 binary, which lacks the macOS 27 fixes. NOTICE.md:48-49 must then say which.
