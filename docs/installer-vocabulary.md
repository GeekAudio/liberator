# Installer vocabulary: the terms as used today (CLL-L20, table only, no renames)

Counts come from a scan of the tracked text files of this repository on 12-02. Left out of the scan: `upstream/`, `vendor/`,
`docs/`, `release/`, `source/`, `realmac27/`, `stock27/`, `native/`, `loader/`, `tests/` (the top-level folder), JSON,
CHANGELOG.md. Test files under `mac/tools/` ARE counted, so test-heavy files lead several lists. Every hit is in
`docs/installer-vocabulary-occurrences.tsv` (term, file, line; 7,725 rows). The "files" column below gives the biggest files
and line numbers for the strings a user reads; the whole list is the TSV. Nothing is renamed here: shipped apps and the
updater reference these paths, so renames wait for after Beta 8 (CLL-L20, L1, L11, L14).

## 1. Product names

| Term | Hits (files) | What it means today | User-facing strings | Proposed single name |
|---|---|---|---|---|
| 1401 | 871 (148) | the Windows app (`windows/App`), its Python engine (`p1401/`), the repository's older name, the Mac-side scripts' prefix in comments, the "1401 Probe" stick | `windows/App/MainForm.cs:17` step names; `windows/App/Disks.cs:179` "Reinstall 1401 Probe"; README.md:11 | **1401** = the Windows app and its engine only |
| Liberator | 71 (14) | the Mac app (`mac/`), this repository, the README title | `README.md:1`; `mac/Resources/index.html:31`; `mac/Resources/app.js` | **Liberator** = the Mac app and this repository. DEVELOPING.md:1 still says "Developing 1401" for this repo and calls `mac/` "Mac app (after the install)" (DEVELOPING.md "What you need" table): make both say Liberator |
| NullMoth | 658 (149) | the company, the NVIDIA driver ("the NullMoth NVIDIA driver", README.md:3, 15), data folders, every `nullmoth-*.sh` script, the "NullMoth v3 kit" | `README.md:3`; `windows/App/MainForm.cs:31, 40` | **NullMoth** = the maker and the driver's brand; never a product on its own |
| Golden Gate | 295 (40) | the one-run move from macOS 15/26 to macOS 27 (`p1401/golden_gate.py`, `mac/Resources/nullmoth-golden-gate.sh`); also used loosely for "macOS 27" itself | buttons "Prepare for Golden Gate", "Cancel Golden Gate", "Remove macOS 27" (`README.md:4, 26, 36`; `mac/Resources/index.html:45, 48`; `windows/App/MainForm.cs:40`) | **Golden Gate** = the move (the button); **macOS 27** = the system. Never "Golden Gate" for the OS |
| Probe | 9 (7) | the USB scanner stick (`Disks.cs` "1401 Probe stick", `p1401/probe_report.py`) | `windows/App/Disks.cs:26, 179` | **1401 Probe** in full on first use, then "Probe"; it is a different stick from the install stick (see stick) |
| beta | 51 (19) | "Liberator Beta N" (release name), `v3.0.0-beta.N` (tag), "this beta" (README.md:6, 39), update channel code | `README.md:6, 39`; `mac/Sources/UpdateChannel.swift` | **Liberator Beta N** for users; the tag spelling stays in release tooling |

## 2. The things the user installs or writes

| Term | Hits (files) | Meanings in use | Where the user reads it | Proposed single name |
|---|---|---|---|---|
| stick | 607 (55) | (a) the macOS install stick 1401 writes (`p1401/usbwriter.py` 143 hits; `windows/App/MainForm.cs` 75); (b) the Probe stick; (c) the user's OpenCore start-up USB (`mac/Resources/index.html:31`, 88: "the USB stick or disk OpenCore started this Mac from") | `windows/App/Disks.cs:188, 194, 198, 264` "stick"; `Disks.cs:177, 259` "USB disk"; `Disks.cs:264` "USB drive"; `windows/App/MainForm.cs:17` "Create the macOS stick" | **USB stick** for (a) and (b), written "USB stick" first, "stick" after; **OpenCore start-up disk** for (c); drop "USB disk" and "USB drive" from user strings (16 hits, `p1401/usbwriter.py`, `windows/App/Disks.cs`, `windows/App/Loc.cs`) |
| installer | 437 (69) | (a) Apple's macOS installer (`p1401/fullinstaller.py`, `p1401/loc.py:113`); (b) the Golden Gate step named "installer" (`mac/Resources/app.js:287, 299` `gginst`); (c) the driver's `install.sh`; (d) 1401 itself, as "the installer" in comments | `p1401/loc.py:113`; `mac/Resources/app.js:287` | **macOS installer** = Apple's only; **driver install** for ours; never call 1401 or Liberator "the installer" |
| kit | 1,027 (38) | (a) the `kit/` directory of this repo (`kit/v3-kit.json`, `kit/laydown`, `kit/driver_apple`); (b) the local macOS 27 kit folder a build needs (`p1401/v3_macos27.py:1-10`); (c) "driver kit" for the NVIDIA payload (`p1401/legacy.py:218, 278`); (d) "kit pin" (`mac/Resources/app.js:131`) | `windows/App/MainForm.cs:175` "macOS 27 (v3 kit, experimental)"; `mac/Resources/index.html` | **macOS 27 kit** in every user string (drop "v3 kit"/"NullMoth v3 kit"); the code name `kit` stays the directory; "driver kit" becomes "NVIDIA driver package" |
| v3 kit / macOS 27 kit | 227 (20) | same bundle as (b), named by driver generation ("v3") in code and by OS in the UI | `windows/App/MainForm.cs:31, 40, 175`; `p1401/v3_macos27.py`; `mac/Resources/nullmoth-v3-kit.sh` | **macOS 27 kit**; "v3" stays only in file and tool names until the rename |
| Mac setup | 9 (7) | the Windows window's step "Build the Mac setup" = the OpenCore EFI for the PC (`windows/App/MainForm.cs:17`; `windows/App/Loc.cs:20`; `p1401/engine.py`) | `windows/App/MainForm.cs:17` | **Mac start-up files** (README already says "startup files", README.md:27, 36) |
| setup (any) | 437 (111) | (a) Apple's Setup Assistant (`kit/laydown/lay-down-27.sh`, `mac/Resources/nullmoth-golden-gate.sh`); (b) `mac/Resources/nullmoth-setup.sh` = the post-install driver setup run by the Mac app; (c) `p1401/finish-setup.sh` = creating the first account from Recovery; (d) "set it up" for the whole move (`README.md:25`) | `README.md:25`; `mac/Resources/app.js:80, 249` "the setup did not finish", "Review the setup log" | **Setup Assistant** = Apple's; **driver setup** = (b); **account setup** = (c); never bare "setup" in a user string |
| engine | 356 (58) | (a) 1401's own Python engine (`p1401/`, `windows/App/Engine.cs:13, 17` folder `engine`); (b) the upstream builder, OpCore Simplify (`p1401/engine.py:1, 51`; `p1401/v3_macos27.py:10` "The upstream engine") | `windows/App/Engine.cs:13` (summary text) | **engine** = (a); **OpCore Simplify** by name = (b) |
| driver | 1,855 (190) | (a) the NullMoth NVIDIA driver; (b) Apple drivers carried to macOS 27 (`kit/driver_apple`); (c) community drivers (`p1401/community_gpu.py`); (d) the directory `kit/driver` | `README.md:3, 10, 15` | **NullMoth NVIDIA driver** (full name) for (a); **Apple driver** for (b); **community driver** for (c) |
| EFI | 772 (82) | the OpenCore start-up folder on the PC's EFI partition; also the "EFI check"/"mount the EFI" tools | `mac/Resources/app.js:322, 381, 492` "Reading the EFI...", "The EFI could not be mounted."; README.md:36 "startup files" | **OpenCore EFI** on first mention in a screen, then "EFI"; "startup files" only for the set Liberator writes or restores |
| NullMothSafe | 21 (8) | the safe-start picker `NullMothSafe.efi` / `mac/efi-safe` | `DEVELOPING.md`; `mac/tools/test_remove_entry.py` | **Safe picker** in user text; the file keeps its name |

## 3. Folders (what each is, for DEVELOPING.md)

| Folder | What it is today | Proposed one-line name |
|---|---|---|
| `kit/` | the macOS 27 kit's manifest, kept-components list, `laydown/` scripts and the driver payload scripts (`driver/`, `driver_apple/`, `driver_test/`); the kexts themselves are NOT tracked | macOS 27 kit definition |
| `p1401/` | the 1401 engine: scan, build, BIOS guide, stick writer, Golden Gate planner, `finish-setup.sh` | 1401 engine |
| `mac/Resources/nullmoth-*.sh` | scripts the Mac app runs (driver setup, Golden Gate, log capture, uninstall, v3 kit) | Liberator scripts |
| `windows/App/` | the C# window of 1401 | 1401 Windows app |

## 4. What stays undecided (needs the owner)
- Whether "1401" or "Liberator" names this repository in public text; DEVELOPING.md:1 and `p1401/` say 1401, the README says Liberator.
- Whether user strings may keep "v3" anywhere.
