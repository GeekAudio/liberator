# Independent review of six BATCH-3.1 driver patches (read-only, against origin/main 45040e97)

Scope: wrong condition, unhandled case, lock across a sleep, overflow in budget maths, a path the host test cannot reach.
Method: `git show` / `git diff 45040e97 b8/<branch>` and the two patch files; surrounding code read from 45040e97.
Nothing was compiled or run (no machines). Findings below are from reading source; each says what was not checked.

Verdicts: #30 HIGH (ineffective for the first framebuffer), #630 HIGH inside its opt-in (VP9 helpers still read the Turing layout),
#288 MEDIUM (two), #602 MEDIUM (a regression for a late 4K monitor on a 256 MB window), #535 clean with a note.
Item 14 (#672) is the reviewer's own and was skipped.

---

## 3. #30 10 bpc / HDR caps (b8/ghd-30 a43e4919) — HIGH

**nvrm-fb.cpp:4454 (patch hunk) vs nvrm-fb.cpp:3254 and 3287-3289.** `publishTimingCaps()` is called once, from
`kapiInit()` (nvrm-fb.cpp:1625, inside kapiInit 1248-1744). `kapiInit()` is called from `start()` at 3254. The only place
`gTenBit` and `gHdrOn` are assigned is in `start()` at 3287-3289, AFTER that call, inside a `static bool done` block. So for
the first framebuffer instance to start, `nvrmOffer10Bpc(gTenBit, gHdrOn, fHdrCapable)` is evaluated with both globals still
false and the range stays 8 bpc only. Only a later instance (second head, second GPU) sees them set.

Failing input: one NVIDIA GPU, one head, boot-arg `nvfb10bit=1`. The range published is 8 bpc; System Settings still shows
no 10-bit mode, which is exactly #30. The patch is a no-op for the common single-head case.

The same ordering already hides the existing `gHdrOn && fHdrCapable` branch at nvrm-fb.cpp:4456 on the first instance, so
HDR10 advertising has the same latent defect (not part of this patch; mention for the HDR tests).

Why the test misses it: `test_fb_hdr.py` checks the pure function's truth table and greps for the source string. It never
orders the boot-arg parse against `publishTimingCaps`.

Fix direction (not applied): parse the two boot-args before `kapiInit()` (move the `done` block above 3254), or call
`publishTimingCaps()` again after it. Add an arm asserting the parse index is less than the `kapiInit()` call index in `start()`.

Not checked: whether anything republishes the range later (grep finds a single call site, 1625).

## 11. #288 re-arm on hot-plug (b8/ghd-288 70d24f97 + aac610af) — MEDIUM x2, rest clean

Checked and fine: `nvrmArmDisplayStack` is a faithful extraction (same writes, same 10x1 s and 25x200 ms loops, `armed` still
means level 1 took); `nvrmRearmNext` truth table (including polls==0 with a head still arming); `polls` int 43200 cannot
overflow; the `return` in the flip block (`if (why) {... return;}`) only runs when `armed==1`, where the watcher is not needed;
no lock is held across `IOSleep` (the thread holds none).

**M1. NVRM.cpp:1211-1230 (the new `if (!armed)` block). Arms with WindowServer up, bypassing the guard that exists to refuse that.**
Earlier in the same function, `if (!OSCompareAndSwap(1, 2, &s->fBootHold)) { LOG("... NOT arming with WindowServer up ..."); return; }`
refuses to arm once the cap has released the hold. The late arm has no such check: after `releaseBootHold` (early release or
cap) WindowServer is running, and the watcher then writes `debug.nvaccelfb 1 then 4`, `nvrmfb_agdc_k5`, `nvrmfb_agdc`,
`nvaccel_iop` live. The comment says that works without a WindowServer restart "on a display that was already up", but the
tree's own guard says the opposite for arming generally. Failing input: no monitor at boot (early release), WindowServer up
on the iGPU, user plugs a monitor 2 h later; the four writes happen under a live compositor. Severity MEDIUM because it is
what #288's reporters did by hand and it may be fine, but nothing in the patch shows it was tested with WindowServer up and
the existing guard contradicts it. Needs the one hardware run the batch note already asks for; do not claim it proven.

**M2. NVRM.cpp:1217-1223 and NVRM::stop (1993-2019). A 24-hour kernel thread with no stop signal.** The thread holds a retain on
`s` for up to `43200 * 2 s` (previously it ended within about a minute). `NVRM::stop()` does not signal or wait for it, so after
`rm_shutdown_adapter` and `gNVRMTab.remove` the thread can still wake, call `nvrmArmDisplayStack` (writes accelerator sysctls)
and `setProperty` on a stopped service. The retain keeps the object alive, so it is not a use-after-free, but arming a shut-down
adapter's display stack is wrong. Also: if the accelerator sysctl never exists (boot-arg nvaccel off) `nvrmSysR` fails every
2 s for a day and the thread never ends.
Fix direction: poll a `fStopping`/`fPassDone` flag in the loop and leave when stop() sets it.

**Low. Not reached:** the CAS-failure `return` (cap released the hold first) leaves before the watcher, so that boot path never
late-arms. Probably intended; say so in the comment.

Tests: `test_rearm_policy.py` covers the pure policy and greps source strings. The thread lifetime and the arming-with-WindowServer
path are not reachable from it.

## 15. #630 RTX 50 AV1/VP9 decode, opt-in (b8/ghd-630 ee9cd731) — HIGH inside the opt-in

**vendor/nvenc/src/vp9dec.c:71-73 (`copy_plane`), 173-182 (`extend_plane`), 185-191 (`extend_edges`): still the Turing layout.**
The patch makes only `vp9dec_read_nv12` layout-aware. These three functions also address the CPU-mapped surfaces, with
`nvenc_in_offset` (Turing's byte mapping):
- `extend_edges` runs for every decoded frame whose size is not a multiple of 64 (1920x1080: height 1080, aligned 1088) and
  copies the last row/column into the padding at Turing offsets, reading the edge pixels at Turing offsets too. On a surface the
  engine wrote in Blackwell's layout (luma 8-bit is Blackwell8Bit per blocklinear.h:22-30), those offsets name other
  coordinates, so the "padding" writes land on valid pixels and the edge reads pick wrong samples. The next inter frame
  references a corrupted picture.
- `vp9dec_migrate` -> `copy_plane` moves reference surfaces between two sessions of different pitch using Turing offsets on
  both sides, which scrambles them when the layout is not Turing.
Failing input: `NVENCVT_BLACKWELL_AV1DEC=1`, an RTX 50 card (class 0xcfb0), a 1920x1080 VP9 stream with an inter frame
(or a resolution change with `vp9dec_migrate`). The first frame is intact, so frame-0 comparison alone would miss it; compare
frame 2 and beyond, and a non-64-multiple size.
Also `vp9dec_read_i420` (vp9dec.c:116) and `av1dec_read_i420` (av1dec.c:103, helper `sample` at 97-101) still use
`nvenc_in_offset`. Nothing in nvencvt_dec.c calls them (only `*_read_nv12`), so they are dead for the VideoToolbox path, but any
caller would get wrong planes.
The AV1 decoder has no extend/copy helper of that kind (checked: only the read functions index the planes).
Fix direction: give `extend_plane`/`copy_plane`/`*_read_i420` the same `gobY/gobC` + `gob_offset(layout, x, y, pitch)` form that
`h264dec_read_nv12` already uses (dec.c:59-76), and add an arm that runs `extend_edges` on a tiled buffer under both layouts.

**Low. av1dec.c:32, nvencvt_dec.c:981, 1024.** `getenv("NVENCVT_BLACKWELL_AV1DEC") != NULL` enables on any value, including
`=0`. The note and comment say `=1`. Match the existing `NVENCVT_NO_*` style or test the value.

**Low. Behaviour on 0xcfb0 when the opt-in is on but `rm_class` returns another value:** `vp9dec_open` has no class gate of its own
(registration is the only gate), so a direct caller of `vp9dec_open` on a class that has no VP9 setup proceeds. Not reachable from VT.

Tests: `test_nvdec_class` covers the class predicate only; no host arm exercises layout-dependent code in vp9dec/av1dec.
Not checked: the Blackwell method values (the header itself says they are unpublished); everything beyond layout.

## 17. #535 scaled desktop on the panel's largest raster (gh535-panel-raster-hidpi.patch) — clean, one note

Checked: `nvrmfb_scaled_desktop_raster_ok` only ever adds acceptances (boot raster as before, or exactly the panel raster) and
returns 0 for an unknown panel (old behaviour); `fPanelW/H` are assigned in `computeScanoutCaps` (called from kapiInit 1499 and
adoptSwappedDisplay 1928), recomputed per display, and zero until then, so `validateDetailedTiming` before that falls back to the
old rule; 7680/4320 clamps apply before the assignment; the stub in `test_scanout_caps.py` gains the two fields.
Note (low): `(mw, mh)` is the maximum width and the maximum height over valid modes taken independently
(nvrm-fb.cpp:3720-3735), so on a panel offering e.g. 3840x1080 and 1920x2160 the pair is a raster no mode has, and the
equality test never fires. That falls back to the old rule (safe direction), but #535's fix then silently does not apply.
Note (unverified): the desktop dimensions (`horizontalScaled/verticalScaled`) are not compared with `fScalerMaxW/H` or the
allocation anywhere in `validateDetailedTiming`. That was already true for the boot raster; the patch makes it reachable on a
panel raster when the firmware lit a smaller one. With `nvfbhidpi` off `fScalerMax*` equals the raster, so a custom mode with a
2x desktop would exceed the allocation. Needs a read of where the framebuffer memory is sized for a scaled mode; not found in
the validate path.

## 18. #602/#364/#462/#489 scanout floor by BAR1 size (gh602-small-bar-scanout-floor.patch) — MEDIUM (design regression), maths clean

Checked: `fBarLen` is a member (nvrm-fb.cpp:604), set by `nvrmDiscoverBar1` in `start()` (3205) before `kapiInit()` (3254) calls
`computeScanoutCaps`, and `adoptSwappedDisplay` runs later; `nvrmfb_scanout_bytes` is 64-bit throughout (no overflow at
7680x4320); the new floors are monotonic in barLen (<=128 MB: 1920x1200, <1 GB: 3440x1440, else 4K); unknown (0) and
>= 1 GB keep the old floor; `nvrmSurfaceBudget` is unchanged; the old API is kept as a wrapper, so other callers still compile;
the test reproduces #602's logged 100,466,688 / 151,191,552.

**M. nvrmfb_scanout_reserve.h (new `nvrmfb_scanout_floor`), used at nvrm-fb.cpp:3762.** The floor depends only on the window
size, not on how many heads share it. The comment's own case (#602) is three heads on 256 MB; the cost is per head (33 MB), so one
head on 256 MB paid 33 MB of 256 and was fine. Now a single head on a 256 MB window reserves 3440x1440 only. Failing input:
RTX 3060 Ti, 256 MB BAR1, ONE head, a 4K monitor identified after boot (the late-EDID case the floor exists for): before the
patch the reservation held 3840x2160; after it, `nvrmfb_scanout_fits(3840, 2160, ...)` fails and the monitor keeps the
ceilings of its own mode list until a restart. That trades #602's multi-head budget for a regression in the single-head late-4K
case, and the test asserts only the 3440x1440 late monitor. Fix direction: pass the connected-head count (or the number of
framebuffer instances) and apply the small floor only when `heads * 4K floor` would exceed a share of the window.
Not checked: whether `fits` failing leaves the head at the boot raster or refuses the mode.

## Not covered by this review
Compile and run of anything; `build_nvrm.sh` on the 620.70.06 tree (batch note); real hardware behaviour of items 3, 11, 15, 17, 18.
