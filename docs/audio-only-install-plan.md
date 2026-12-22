# AUD-A1: NMXAudio on every macOS 26/27 build: what the shipped installer would have to skip

Offline reading of `package/install.sh` at rel/driver origin/main 45040e97 (803 lines). Nothing run, nothing patched. The audio block is
lines 294-309 and already exists there (the route note that the checked-out branch lacks it is true of that branch only).

## Why a flag in the existing script is the wrong shape
`install.sh` is an NVIDIA installer from top to bottom. Lines mentioning NVRM, NVAccel, NVMTL, GPUBundles, nvrm, NVPrimary, boot-args or nvoff, per section:

| section | lines | NVIDIA-specific lines |
|---|---|---|
| before step 1 (`KEXTS="NVRM NVAccel NVRMFB NVRMAGDC"` at line 10) | 129 | 4 |
| 1. this Mac (line 146: `die "no NVIDIA GPU found on PCI"`; 165-171 the card-id table) | 44 | 5 |
| 2. package integrity (SHA256SUMS, both accelerators present) | 158 | 12 |
| 3. test kernel collection (checks "all four kexts" by bundle id) | 32 | 2 |
| 4. back up | 24 | 1 |
| 5. install | 129 | 23 |
| 6. boot-args, 6b last-good fallback, 6c desktop-up counter | 5, 54, 228 | 1, 4, 14 |
| end: panel brightness, AGDC, WindowServer reports | rest | NVIDIA display state |

Of these, only steps 3 (kernel collection preflight with `kmutil create -n aux`), 4 (backup), the install copy of one kext, and a verification
that the aux collection holds NMXAudio are shared with an audio-only run. Steps 6, 6b and 6c exist to recover a GPU driver that fails to start
and would, run for an audio-only install, restore a driver that was never installed.

## Recommendation (design, not done)
A second script `install-audio.sh` that sources the shared helpers (`step`, `ok`, `die`, `backup_copy`, `kmutil_blocker`, the lock and rollback
functions at lines 21-123) and runs only: macOS >= 26 check; package integrity for the NMXAudio files only; test collection with `KEXTS=NMXAudio`;
backup; copy; real collection; verification by `kmutil showloaded`. The helpers would move into a `lib.sh` both scripts source, so there is one
copy. This is the shape of `kit/driver_test/install-igpu.sh:99-128`, which already links NMXAudio on a PC with no NVIDIA driver (route, A1 item 4).

Count of what the new script needs: 5 helpers reused, about 5 steps new, no change to the NVIDIA path if the helper move is a pure move
(byte-identical `install.sh` behaviour is checked by running the existing install tests before and after).

## Gate to lift on the audio block itself
- Line 296 `[ "$MAJ" -ge 26 ]`: audio only from macOS 26. For AUD-A6 (macOS 15 PC with a codec AppleALC has no layout for) this gate and the kext's
  own gate (`nmx_audio_kext.cpp:352-361`, `version_major >= 25` unless the `nmxaudio=` boot-arg) must both open; the boot-arg half is useless
  without the install half.
- Line 298: the class-code probe `class-code = <00030400>` finds only class 0x0403. A DSP-mode Intel controller is class 0x0401
  (AUD-A4, `p1401/audio_hw.py`); whether NMXAudio can attach to it is RAU-R1, which needs one machine.

## What blocks the dependent rows
- AUD-A2 (policy switch from VoodooHDA to NMXAudio as the default on 26) cannot land first: until A1's audio-only install exists, a non-NVIDIA 26
  build that dropped VoodooHDA from its EFI would end with no audio driver at all. The owner's 12-02 override also keeps the AppleALC and
  SimpleHDA choices, so only the default and the double-bind rule change.
- AUD-A6 as above.
