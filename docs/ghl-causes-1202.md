# Causes for the 35 open Liberator issues (GHL, 12-02)

Source: the 35 issues marked `[~]` in `drv-fix/docs/gh-status-1202.tsv` (GHL-23 is closed by the reporter). Issue bodies are not stored locally (only titles in `research-1202/coverage/gh-issues-liberator.json`), so every cause below is from the tree and the cluster notes, not from the reports' own logs. Read-only; nothing was built, run or posted.

## Result

- Of 35: 8 are fixed in this tree and wait for the reporter to retest (#7, #16, #20 first part, #8, #11, #12, #14, #9), 2 are fixed on b8/lib-clean only (#3, #33, commit e6dd4e0, not in this branch), 4 need only an answer, and 21 need a run or the reporter's log. Of those, #1, #15, #37 and #20 have a candidate site in source that one Mac Pro check (R16, R17) decides.
- No fix patch was written. The one self-contained site I found (signing `a2xhost-cat` at install, #37) would change shipped behaviour on a guess, so it waits for R17 (below).
- The repeated finding: I did not find where the tree names which call inside go(2) fails (G5), and no run on our own hardware reproduces G5, G6, G9 or G10 (a reporter's card or board).

## Groups and causes

### G1 Finder crash in the guard (GHL-1, GHL-15)

- **#1** (needs-run): Cause not found in source. The only stack is the reporter's crash zip, which is not in the tree. Sites to read against it: every native call runs inside `__arm2x86_eh_guard` (a64_rt.c:689, :742, :826 -> eh_guard.ll), the personality walks guest frames up to 1024 deep (a64_eh.c:290) and keeps 64 records per thread (a64_eh.c:320); a thread other than main gets its arm64 stack from `__arm2x86_ensure_stack` (host_doors.c:29, 8 MB) but runs the interpreter on the pthread's own native stack, and the low-stack probe is host.c:2085 (flags < 96 KB left). Decided by: R16: Finder, ten windows, on the Mac Pro with the synced engine; keep the .ips and the faulting address against the thread stack bounds.
- **#15** (needs-run): Same class as #1 (Vega 164c, Beta 4). Possibly the same overflow; not proven. Beta 4 engine predates the sharingd/Finder keep-up changes (CHANGELOG.md:34). Decided by: R16, then ask the reporter to retest on the next beta.

### G2 a2xhost-cat killed in signature validation (GHL-37, GHL-20)

- **#37** (needs-run): Candidate cause: install-system.sh re-signs `a2xhost-mac` and `a2xhost` on the target (`codesign -f -s - ... --entitlements`, lines 121-125 and 138) but places `a2xhost-cat` as built (line 129, no re-sign). A binary signed at build time on another machine can fail validation on 27.2 where a locally signed one passes. Not proven; `a2xhost-cat.unsigned` is shipped beside it (line 154) but nothing in the tree uses it. Decided by: R17: on the Mac Pro `codesign -dvvv --verify --strict /usr/libexec/a2x/a2xhost-cat` and the same for a2xhost-mac; if cat is invalid or flagged differently, the patch is: sign cat at install like mac (needs the entitlements it should carry, not in the tree).
- **#20** (fixed-retest): "could not copy Dont" fixed in Beta 6 (CHANGELOG.md:37). The second part of the report is the a2xhost-cat stop, same as #37. Decided by: R17.

### G3 staging and kit (GHL-7, GHL-16, GHL-33, GHL-3)

- **#7** (fixed-retest): Staging field error fixed in Beta 6 (CHANGELOG.md:39; test_plist_values_macos15.py). The part without a display on the GB206M laptop is a driver question: needs the nvload log. Decided by: the reporter's nvload log on Beta 7.
- **#16** (fixed-retest): Same as #7 (CHANGELOG.md:39). Decided by: reporter retest.
- **#33** (fixed-other-branch): e6dd4e0 (b8/lib-clean, not in this branch): an installed but unusable kit says which check failed instead of "not public"; the message text itself is p1401/v3_macos27.py:136. Which check fails on that MacBook is unknown until the new message is seen. Decided by: reporter sends the new message.
- **#3** (fixed-other-branch): e6dd4e0: done text says to leave FileVault off. A real Setup Assistant pass on 27 is not verified. Decided by: a real Setup Assistant run (R10 end-to-end covers it if it is a fresh account).

### G4 gate rejects Intel-only and real Macs (GHL-8, GHL-11, GHL-12, GHL-14, GHL-32, GHL-9)

- **#8** (fixed-retest): CHANGELOG.md:80 (Beta 4: the button no longer asks for an NVIDIA card). The message that remains for MacBooks without a detected card is mac/Resources/app.js:125 and is covered by mac/tools/test_update_ui.js:58. Decided by: reporter retest on Beta 7.
- **#11** (fixed-retest): Same as #8. Decided by: reporter retest.
- **#12** (fixed-retest): Same as #8 (Beta 3 report). Decided by: reporter retest.
- **#14** (fixed-retest): Same gate stop as #12 on Beta 4; fixed since. Decided by: reporter retest on Beta 7.
- **#32** (needs-run): 2017 iMac with OCLP Sequoia rejected on Beta 6 as "no supported NVIDIA card". Beta 7 changed the gate; whether this machine now routes is not shown by anything in the tree. Decided by: reporter retest on Beta 7.
- **#9** (fixed-retest): The shell gate now has three EFI kinds (mac/pc/1401, nullmoth-golden-gate.sh:368-370) and only the last says "a 1401 build" (:1444). The Python gate still requires a 1401-made EFI by design (p1401/golden_gate.py:246, `is_1401_efi` at :71), which is the 1401 app's path, not Liberator's. Decided by: reporter retest on Beta 7.

### G5 go(2) 0xe00002c7 (GHL-31, GHL-24, GHL-40)

- **#31** (needs-run): Cause not found in source. nvload.sh:30-41 retries go(2) once after clearing the start guard; it does not name which call inside go(2) returns the code. 0xe00002c7 is kIOReturnUnsupported. A test that nvload.sh prints the failing call is the planned offline step. Decided by: R18: the reporter's nvload log (kernel log between "go(2) begins" and "failed"); no Mac Pro run.
- **#24** (needs-run): Same fault as #31 (RTX 3060 GA106); the WindowServer SIGSEGV loop after it is downstream. Decided by: R18.
- **#40** (needs-run): Same fault as #31. Decided by: R18.

### G6 external disk root (GHL-22, GHL-29)

- **#22** (needs-run): nx_get_volume_group(<uuid>) failed with error 2: the kernel looks for the volume group of the Data volume; the install uses the Data volume's UUID as the group's (kit/driver_apple/install-apple.sh:73). Whether the external container is seen early enough is unknown. Decided by: R19: verbose boot photo and kernel log past the first failure from that Dell.
- **#29** (needs-run): "Still waiting for root device" on an external SATA SSD, iMac18,2: storage driver or container visibility, same family as #22. Decided by: R19.

### G7 iMac19,1 (real Mac) (GHL-27, GHL-30)

- **#27** (needs-run): Black screen on the stock EFI; kernelmanagerd blocked by a2x so no AMD or audio kext loads. The aux-collection request fix is in the tree (source/interp/kreq_auxkc.c, since Beta 5): an Intel-style request names both collections, which the kernel accepts only once per boot. Whether it ran on this Mac is not in the report. Decided by: Session A step 3 (R2 reports kernelmanagerd faults on the Mac Pro, same stack); the iMac itself needs its log.
- **#30** (needs-run): Same Mac as #27; the EFI/BOOT folder choice is read from OpenCore's boot path (7e2039e). Decided by: reporter retest on the latest beta.

### G8 desktop up but broken (needs logs) (GHL-25, GHL-26, GHL-28)

- **#25** (needs-run): Stuck at wallpaper with no Dock or menu bar. The tree has a guard that brings Finder forward when nothing owns the menu bar (CHANGELOG.md:32) and the sharingd/Finder/Dock keep-up (:34); this is the Beta 5 report. Likely the CAR-MP-CAT class (a2xhost-cat start; source has the fix, b015336). Decided by: R8 sweep on the Mac Pro; the reporter's log.
- **#26** (needs-run): White screen. Same as B7B-14: the log shows the head running, the first flip accepted and no fault line, so the white is not explained. Decided by: R9: a photo and the WindowServer log from the reporter.
- **#28** (needs-run): Applications fail to launch or are slow (Beta 6). Nothing to find without an app name and a crash report. Decided by: the reporter's crash report.

### G9 boot hangs and platform (needs logs) (GHL-21, GHL-10, GHL-34, GHL-38, GHL-39)

- **#21** (needs-run): WindowServer parks in IOKitWaitQuiet with every ACPI CPU nub at busy 1. No source site for the wait in this tree; needs the ioreg dump. Decided by: ioreg -l from that PC.
- **#10** (needs-run): Razer Blade 18: hang after NVRM starts. Driver side. Decided by: verbose boot photo and the Liberator log.
- **#34** (needs-run): "rootvnode is not set": AppleNVMe initialisation failed (PXSX07/PXSX02). Platform row PLT-C3. Decided by: boot photo, board and BIOS version.
- **#38** (needs-run): Still reboots on Beta 7 (BUG-15). Decided by: photo of the last verbose screen.
- **#39** (needs-run): 7800X3D past EXITBS after raising two patch caps, then stuck in userland. The caps are not named in the tree; the reporter has the values. Decided by: the reporter's two values and logs.

### G10 Intel iGPU (needs that laptop) (GHL-13, GHL-4)

- **#13** (needs-run): HD 5500: NMXGPU probes but does not attach (0xdc008017 line). Decided by: the laptop's log (R7 class).
- **#4** (needs-run): UHD 620 support question; no UHD 620 PC has run it. Decided by: a real iGPU PC (R7).

### G11 reports and questions (GHL-2, GHL-35, GHL-36, GHL-41)

- **#2** (answer-only): Works report (9800X3D, X670, RTX 5080); the two changes turn into kit defaults for Zen 5 once the reporter names them. Decided by: reporter reply.
- **#35** (answer-only): Support question (i3-8100 with GTX 1650): needs the log and BIOS graphics mode. Decided by: reporter reply.
- **#36** (answer-only): MacBookPro14,2 question: answered from the changelog; needs a run on the latest beta. Decided by: reporter run.
- **#41** (answer-only): Mac Pro 6,1 data point. Decided by: reporter reply.

## Runs added (Session A in `lib-runs-needed-1202.md` gets R16 and R17)

- R16 (G1, #1 and #15): Finder, open ten windows, on the Mac Pro with the synced engine. Pass: no Finder report in DiagnosticReports for 10 minutes. If it crashes, keep the .ips: the faulting address against the thread's stack bounds decides whether the overflow is the native thread stack (then the interpreter needs a larger stack for non-main threads) or the guard recursing.
- R17 (G2, #37 and #20): `codesign -dvvv --verify --strict` on `/usr/libexec/a2x/a2xhost-cat` and `a2xhost-mac`, and the AMFI line from `log show` for the first Catalyst start. Pass: both verify and carry the same flags. If cat is the odd one, the patch is to sign it at install like -mac (install-system.sh:121-129); its entitlements are not in this tree and must come from the kit builder.
- R18 (G5), R19 (G6): reporter logs only, no run on our hardware.

Not covered: GHL-23 (closed by the reporter). The TSV is `docs/ghl-status-1202.tsv`.
