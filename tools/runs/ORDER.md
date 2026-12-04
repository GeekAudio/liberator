# Hardware runs R1 to R19: one script each, grouped into sittings

Every script is read-only on its target. None restarts a machine, none touches boot files, kernel collections or startup
kexts, and each one's `--selftest` scans its own text for the commands that would. Restarts, installs and the owner's
approvals stay with the people running the sitting. The scripts check, print and keep evidence.

## How to run one

```
NM_TARGET=<ssh host | local> NM_EXPECT_OS=27 tools/runs/R8.sh
```

- Preflight first: the script refuses (exit 2, "REFUSED: ...") unless the target answers over ssh and reports the macOS major
  version in `NM_EXPECT_OS` (and a build starting with `NM_EXPECT_BUILD` when that is set).
- Output: one line per plan row, `PASS|FAIL|UNKNOWN <row id> <text>`. Exit status 1 if any line is FAIL.
- Evidence: `$NM_EVIDENCE_ROOT/R<n>-<date>-<time>/` (default `./run-evidence/`), holding every command's output, its exit
  status, `preflight.txt` and `verdicts.txt`. A run can be judged again later without the machine:
  `NM_AI_TOGGLE=present tools/runs/R6.sh --evaluate <evidence folder>`.
- `UNKNOWN` means the program could not decide (a missing file, an empty answer, or a fact only a person can read, such as
  whether Weather draws its data). Every such case says which `NM_*` variable settles it.
- `tools/runs/R<n>.sh --selftest` needs no machine: it feeds a canned pass, a canned fail and an empty folder through the
  script's evaluation. Run `for f in tools/runs/R*.sh; do "$f" --selftest || echo "$f"; done` on the mini before the sittings.
  These scripts were checked with `bash -n` only; the selftests have not been run.

## Sitting 1: the Mac Pro on 27 with the engine-synced kit (about 55 minutes of waiting)

The owner restarts it into 27 first (from Tahoe with `bless --nextonly`, per the Mac Pro rule); nothing here does that.
Then, in this order, with `NM_TARGET=<the Mac Pro> NM_EXPECT_OS=27`:

| order | run | rows | what it waits for |
|---|---|---|---|
| 1 | R8 | B7B-21, CAR-B7-21, CAR-MP-CAT, CAR-MP-PHONE, CAR-MP-STORM | 10 minutes of `log stats` (NM_WAIT=600); give `NM_INSTALL_SYSTEM=<path to install-system.sh>` to add its verify |
| 2 | R2 | BRD-S2 | nothing |
| 3 | R1 | BRD-S1, B7B-3 | up to 10 minutes for Spotlight to find Safari after the index rebuild |
| 4 | R3 | B7B-4, CAR-B7-4 | 25 seconds; then look at the Weather window and set `NM_WEATHER_DRAWS=yes|no` |
| 5 | R4 | B7B-5, CAR-B7-5 | 15 seconds |
| 6 | R5 | B7B-7, CAR-B7-7 | 5 minutes of watching sharingd; the transfer itself is the PC and iPhone sitting |
| 7 | R16 | GHL-1, GHL-15 | 10 minutes with ten Finder windows (it closes exactly those windows afterwards, by id, and says so if one stays) |
| 8 | R17 | GHL-37, GHL-20 | nothing |

R6 (Apple Intelligence) can also be run here once the toggle has been looked at.

## Sitting 2: the test PC on 27 with the final app and kit

`NM_TARGET=<the PC> NM_EXPECT_OS=27`, in this order, because R10 is the release check and goes last:

1. R5 with an iPhone in hand and `nullmoth-setup.sh --itlwm on` done (B7B-7, CAR-B7-7): send and receive one file, then
   `NM_AIRDROP_RESULT=pass|fail`.
2. R14 (CAR-B7-9) with `NM_WIFI_IF`, `NM_SSID` and `NM_ACK_NOT_OVER_WIFI=1`; the control connection must be Ethernet or local.
3. R6 (B7B-8, CAR-B7-8): look at Settings > Apple Intelligence & Siri, then `NM_AI_TOGGLE=present|absent`.
4. R15 (CAR-B7-1) in two parts: `NM_PHASE=before` now; the owner installs one real point update through System Settings
   (the script never installs or restarts); then `NM_PHASE=after NM_BEFORE_DIR=<the before evidence folder>`.
5. R10 last (B7B-15, and the repeats B7B-4, CAR-B7-4, B7B-5, CAR-B7-5): it runs R3 and R4 itself.

## Sitting 3: other hardware, each on whatever machine is in front of you

| run | machine | rows | variables |
|---|---|---|---|
| R7 | a hybrid laptop with `--hybrid copy`, or an Intel-display PC | B7B-10, B7B-S3 | `NM_REPORT` if the report is not under the user's folders |
| R11 | a PC with an RX 400/500/5000/6000 card, then an APU PC | B7B-AMDdGPU, B7B-S2; B7B-AMDiGPU, B7B-S4 | `NM_KIND=dgpu` or `apu` |
| R12 | the PC with a SATA SSD attached | B7B-Disks, B7B-S1 | `NM_TEST_VOLUME=/Volumes/<the disk>` for the 1 GB write check |
| R13 | a Ryzen PC; also a Raptor Lake board for the audio row | B7B-CPUs, B7B-S5, B7B-S6 | `NM_REPORT` as above |

## Sitting 0: no machine, start these first because they wait on other people (R9, R18, R19)

They read what the reporters send. Put the files in `NM_LOGS` and run with `NM_LOGS=<folder>` (no NM_TARGET).

- R9 (B7B-14), the reporter of NM-4T74KWR3: a photo of the white screen, and the output of
  `log show --predicate 'process == "WindowServer"' --last 5m` saved as a text file with "windowserver" in its name.
  After looking at the photo, `NM_PHOTO_READ=ok`.
- R18 (GHL-31, GHL-24, GHL-40): each reporter's nvload logs from a boot where the screen stayed on the boot console, in
  `NM_LOGS/<row id>/`. The run reports FAIL while the error code 0xe00002c7 is in them.
- R19 (GHL-22, GHL-29): each reporter's photo of the verbose boot (boot-arg `-v`) and the kernel log of a boot with the disk
  attached, in `NM_LOGS/<row id>/`.

## Assumptions to check on the first real run (each is caught by an UNKNOWN or by the saved raw output)

- `wins.js` asks the window list over ssh; if the ssh session cannot reach the window server it prints nothing and R3, R4
  and R8's window rows read UNKNOWN.
- R8's message rate parses `log stats --per-process` as "process name, then its count"; if the format differs the row reads
  UNKNOWN and the raw output is in `stats_before.txt` and `stats_after.txt`.
- R7, R10 and R13 find the report as the newest `reached-desktop.txt` under the user's Library, Documents or Desktop.
- R10's "healthy" is a case-insensitive match for `NM_HEALTHY_RE` (default `healthy`) in the report.
- R12's read-back can come from memory; the SHA-256 comparison still shows whether the write arrived.
