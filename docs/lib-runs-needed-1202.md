# Runs needed for the open Liberator rows (12-02)

Every run below needs the Mac Pro, the test PC, a VM or other hardware, so it is the lead's and the owner's to run. R-numbers are stable ids; the list is in running order.

## SESSION A: one Mac Pro 27 session with the synced engine (covers R8, R1, R2, R3, R4, R16, R17 and part of R5)

Before the session (offline, lead): apply `~/Work/apple/b8/patches/engine-sync/01..09` to b8/lib-cover and run `syntax-check.sh` on the mini (done on e433b48: 54 compiles, 0 failed); build the engine on the a build host; build the kit with it; owner gives the restart go (R8 needs it). Nothing here was run; the checks below are what each row's pass needs, written from the mechanisms, not from a run.

1. Install: put the engine-synced kit on the Mac Pro (`install-system.sh`), then restart into 27 (owner's go, from Tahoe use `bless --nextonly`, per the Mac Pro rule). Pass: desktop reached, `install-system.sh verify` clean.
2. R8 sweep right after boot: `wins.js` per pid, `log stats` 10 min, Broadcom Wi-Fi interface. Pass: 14 Catalyst windows; runningboardd/launchd/logd each under 50 messages/s; the Wi-Fi interface is listed.
3. R2 faults: `log show --last 1h --predicate 'process in {"hybridsearchd","iconservicesagent","bluetoothd","kernelmanagerd"} AND messageType==fault'`. Pass: 0 for each; otherwise keep the first fault line of each.
4. R1 Spotlight (selector forwarder, patch 01; SIPersistentID flags): `mdutil -E /`, wait 10 min, `mdfind -name Safari | wc -l` and `mdls -name kMDItemFSName /Applications/Safari.app`. Pass: count above 0, `mdls` prints the name (not null), mds log has no "Permission for 0 items" and no fault 0x18 in objc_msgSend.
5. R3 Weather (patch 01): open Weather. Pass: the window draws data and no SIGBUS report for it appears in `~/Library/Logs/DiagnosticReports`. This moves R3 from the PC to the Mac Pro; it needs Weather to be present there (not checked).
6. R4 browsers: open Safari, Chrome, Firefox once each. Pass: a window per browser; record any that has none (Chrome and Firefox need to be installed there, not checked).
7. R5 part (patches 02 and 03, callback args and callee pop): `launchctl print system | grep -i sharingd`, then 5 minutes later `log show --last 5m --predicate 'process == "sharingd"'`. Pass: sharingd running the whole time with no exit 139 and no "guest sp moved by" line; before the engine sync it died about every 9 s.
8. R16 (GHL-1, GHL-15): open Finder windows, ten of them, and wait 10 minutes. Pass: no Finder report in DiagnosticReports. If it crashes keep the .ips and read the faulting address against the thread's stack bounds.
9. R17 (GHL-37, GHL-20): `codesign -dvvv --verify --strict` on `/usr/libexec/a2x/a2xhost-cat` and on `a2xhost-mac`. Pass: both verify with the same flags; if cat differs, the fix is to sign it at install like -mac (kit/system/install-system.sh:121-129).
10. Keep: `log show --last 30m` for the whole session, the diagnostic reports folder listing, and `uname -a`. Pass text for the session: steps 2 to 9 all pass in one boot, with no new report in DiagnosticReports for any of the checked programs.

What this does not cover: the actual AirDrop transfer (R5, needs Intel Wi-Fi PC and an iPhone), R6, R7, R9 to R15. R10 (PC end-to-end with the final kit) stays last because it is the release check, and it repeats Weather and the browsers once on the PC.

## Running order of all rows
- R8 [SESSION A, step 1] Mac Pro restart (owner approval): restart into 27, then window sweep `wins.js` per pid (pass: 14 Catalyst windows), `log stats` for runningboardd/launchd/logd 10 min (pass: under 50/s), `ifconfig` for the Broadcom Wi-Fi interface with the staged stack loaded, install-system.sh verify boot.
- R1 [SESSION A] Mac Pro 27, Spotlight (BRD-S1, B7B-3): `mdfind -name Safari | wc -l` after a fresh `mdutil -E /` and 10 minutes; pass if the count is above 0 and the mds log has no "Permission for 0 items".
- R2 [SESSION A] Mac Pro 27 (BRD-S2): `log show --last 1h --predicate 'process in {"hybridsearchd","iconservicesagent","bluetoothd","kernelmanagerd"} AND messageType==fault'`; pass if each shows 0 after the next engine build, else read the first fault line.
- R3 [SESSION A on the Mac Pro; PC repeat only inside R10] Weather (B7B-4, CAR-B7-4): clean Beta 8 install on the PC with the engine rebuilt from source/interp; pass if the Weather window draws data. Prerequisite: the shipped engine source (mini b7-guestenv) copied into repo source.
- R4 [SESSION A on the Mac Pro; PC repeat only inside R10] Browsers (B7B-5, CAR-B7-5): on the PC, open Safari, Chrome and Firefox once each; record window / no window per browser.
- R5 [SESSION A covers only "sharingd stays up"; the transfer itself still needs the PC and an iPhone] AirDrop (B7B-7): Intel Wi-Fi PC with `nullmoth-setup.sh --itlwm on` (see lib-cover ForbiddenItlwm stage) and an iPhone; send and receive one file; keep the AirDrop lines of `log show`.
- R6 Apple Intelligence (B7B-8): 27 install; Settings > Apple Intelligence & Siri shows the toggle; keep the vane's eligibility log lines.
- R10 PC end-to-end install of the final app and kit (B7B-15); pass if the desktop is reached and the report's start line says healthy.
- R7 Hybrid laptop and Intel iGPU PC (B7B-10, B7B-S3): one real iGPU + NVIDIA laptop with `--hybrid copy`; pass if the desktop is reached and the next report's `display adapters:` line shows the iGPU as "driver attached".
- R13 Ryzen PC (B7B-CPUs, B7B-S5, B7B-S6): boot the new build to the desktop and check the report's `audio hardware:` and `audio driver (NMXAudio):` lines.
- R11 AMD dGPU / APU (B7B-AMDdGPU, B7B-S2, B7B-S4): a PC with an RX 400/500/5000/6000 card, and an APU PC; pass if the desktop draws and `system_profiler SPDisplaysDataType` shows Metal.
- R12 SATA (B7B-Disks, B7B-S1): attach a SATA SSD to the PC; boot to 27 and `diskutil list`; pass if the disk appears and one 1 GB write/read verifies.
- R14 Wi-Fi 5 GHz (CAR-B7-9): on the PC, 20 connect attempts on 5 GHz with the RTL8922AE daemon log; pass if at least 19 associate; record the reason for each failure.
- R15 Apple update (CAR-B7-1): on a 27 install take one real point update from Apple's update service; keep the softwareupdate log and the next boot log.
- R9 B7B-14: ask the reporter of NM-4T74KWR3 for a photo of the white screen and `log show --predicate 'process == "WindowServer"' --last 5m`.

- R16 [SESSION A step 8] Finder ten windows (GHL-1, GHL-15), see Session A.
- R17 [SESSION A step 9] codesign check of a2xhost-cat (GHL-37, GHL-20), see Session A.
- R18 GHL go(2) 0xe00002c7 (GHL-31, GHL-24, GHL-40): the reporters' nvload logs; no run on our hardware.
- R19 GHL external disk (GHL-22, GHL-29): verbose boot photo and kernel log from the reporters.
