# Engine drift: repo source/interp vs the shipped copy (12-02)

Compared `source/interp` on branch b8/lib-cover against `~/Work/apple/b8/ref/b7-guestenv-1202/candidate/interp` (the mini copy). Read-only; nothing here was built or run.

## Result

- In interp: 63 files differ and 38 exist on one side only (tests, probes, one-off scripts or kit-only files, listed at the end). Interp is not the whole copy: see "Whole-copy comparison" (copy root, fixtures, translator).
- A hunk counts as real code when it adds or removes at least one statement after comments and whitespace are removed. 82 such hunks, in 14 files (.c and .h only; scripts and assembly were not classified). The other differing .c/.h files differ only in comments, whitespace and the marker characters the public repo strips.
- The repo is **not** a superset of the copy and not a subset: the copy has code the repo lacks (the selector forwarder behind the Weather fix, the 7th/8th-argument callback copy, the Swift door argument re-push) and the repo has code the copy lacks (the SIPersistentID access wrapper with its stack flags, in abi_spi.c). Much of the copy-only code in host.c sits inside `#if !A2X_SHIP`, which the public repo drops on purpose, so a sync must be hunk by hunk, not a file copy.
- Consequence: the kit cannot be rebuilt from the repo today. Decision for the owner: sync the repo from the mini copy (then re-strip markers), or accept the copy as the build source and treat the repo as a reduced public form.

## The 10 biggest real hunks (statement count, then where)

1. host.c copy@3600 (+83): diagnostic wrappers (an xpc data dump wrapper and exit/argv traces) inside `#if !A2X_SHIP`; debug-only, absent from the repo by design.
2. objc_bridge.c copy@1734 (+57): the selector table and the `a2x_fwd_sret` forwarder, so a plain C function that tail-calls an objc_msgSend stub returns through the same memory buffer. It is the cause of the Weather fault and of mds dying on file-name queries; patches/b7b-4-port-fwd-sret-to-repo.patch ports it.
3. host.c copy@3535 (+32): more `#if !A2X_SHIP` exit and argv diagnostics.
4. cb_host.c copy@118 (+20): the callback door copies the 7th and 8th integer arguments from the native stack into x6/x7 and an aligned stack area before entering guest code, because x86-64 passes them on the stack and arm64 expects registers.
5. host.c copy@3988 (+19): `a2x_fix_responsibility`, which appears to read and set the process responsibility through a libSystem call (inferred from the declaration, not run).
6. a64_rt.c copy@665 (+13): the Swift door takes a pop count and re-pushes extra stack arguments for a callee with more than 6 integer arguments; the repo calls the door without it.
7. objc_bridge.c copy@1800 (+10): the method-list scan also records selector-to-IMP pairs for the forwarder in hunk 2.
8. abi_sbx.c copy@5 (+9): `sbx_entitled()` reads the process entitlement blob through csops to decide the sandbox stand-in's answer.
9. abi_spi.c repo@195 (repo only in interp, 9): both sides have a `SIPersistentIDStoreCheckAccessAndScopesForOIDs` wrapper. The repo's lives in interp/abi_spi.c (commit de5b6e2); the copy's is `abi_siaccess.c` at the copy's root (`__arm2x86_abi_si_CheckAccessAndScopesForOIDs`, bound by `patch_siaccess.py`), outside interp. See "Whole-copy comparison" below.
10. host.c copy@1969 (+9): when a crash lands at rip 0 it reads 40 stack words below rsp for the stop record; diagnostics only.

## Per file (raw lines added/removed going from the repo to the copy; real = statement-level hunks)

| file | + | - | real hunks |
|---|---|---|---|
| a2xdispatch.c | 32 | 12 | 2 |
| a2xpre.c | 3 | 8 | 2 |
| a64_all.c | 1 | 1 | 0 |
| a64_brsys.c | 13 | 13 | 0 |
| a64_cache.c | 11 | 11 | 0 |
| a64_cache.h | 1 | 1 | 0 |
| a64_crypto.c | 8 | 8 | 0 |
| a64_dpimm.c | 6 | 6 | 0 |
| a64_dpreg.c | 7 | 7 | 0 |
| a64_eh.c | 15 | 15 | 0 |
| a64_est.c | 5 | 5 | 0 |
| a64_esttab.h | 3 | 3 | 0 |
| a64_fp.c | 4 | 4 | 0 |
| a64_fpsc.c | 9 | 9 | 0 |
| a64_lane.h | 1 | 1 | 0 |
| a64_ldst.c | 8 | 8 | 0 |
| a64_ldstruct.c | 4 | 4 | 0 |
| a64_priv.h | 11 | 11 | 0 |
| a64_rt.c | 118 | 71 | 7 |
| a64_simd.c | 10 | 10 | 0 |
| a64_simd3.c | 8 | 8 | 0 |
| a64_simdfp.c | 23 | 23 | 0 |
| a64_simdidx.c | 2 | 2 | 0 |
| a64_simdsh.c | 6 | 6 | 0 |
| a64_util.c | 21 | 21 | 0 |
| a64i.c | 3 | 3 | 0 |
| a64i.h | 10 | 9 | 0 |
| a64slot.c | 28 | 28 | 0 |
| abi_audit.c | 10 | 10 | 0 |
| abi_sbx.c | 14 | 1 | 2 |
| abi_sls.c | 8 | 8 | 0 |
| abi_spi.c | 5 | 25 | 1 |
| audit_abi.c | 22 | 22 | 11 |
| cb_host.c | 62 | 19 | 4 |
| compat_roundeven.c | 8 | 8 | 0 |
| gss_abi.c | 12 | 12 | 6 |
| guest_infoplist.c | 9 | 9 | 0 |
| guest_sections.c | 10 | 10 | 0 |
| host.c | 570 | 297 | 23 |
| host_doors.c | 10 | 10 | 0 |
| host_facts.c | 9 | 9 | 0 |
| kreq_auxkc.c | 9 | 9 | 0 |
| ls_gate.c | 19 | 19 | 5 |
| machofix.c | 14 | 14 | 0 |
| mkcbslots.py | 5 | 5 | n/a |
| mkhost-mac3.sh | 8 | 8 | n/a |
| mkhost.sh | 7 | 7 | n/a |
| mkrftable.py | 15 | 23 | n/a |
| mksigtable.py | 52 | 55 | n/a |
| narrow8.h | 1 | 1 | 0 |
| objc_bridge.c | 342 | 244 | 8 |
| rf_table.h | 9 | 2 | 2 |
| sig_door.c | 41 | 41 | 0 |
| sig_guest.c | 9 | 9 | 0 |
| sig_table.h | 13 | 12 | 0 |
| sl_display.c | 7 | 6 | 0 |
| spawn_arch.c | 4 | 4 | 0 |
| swift_vlb.c | 2 | 2 | 0 |
| swift_xi.c | 4 | 4 | 0 |
| tlv.c | 6 | 6 | 0 |
| vararg.c | 74 | 98 | 2 |
| vtail.h | 13 | 13 | 0 |
| ws_quartz.c | 27 | 27 | 7 |

## On one side only

- Only in the copy: `abi_dsquery.c`, `abi_vproc.c`, `armident.c`, `fixtest.c`, `fixtest.sh`, `framewalk.py`, `hello.c`, `hosttest.sh`, `icert.c`, `icert.py`, `icert.sh`, `libgreet.c`, `mkhost-mac.sh`, `mkhost-mac2.sh`, `nanprobe.c`, `patch-r15b.py`, `patch_audit.py`, `patch_cb_arg78.py`, `patch_guestplist.py`, `patch_guestsect.py`, `patch_reportnofd.py`, `patch_sa_native.py`, `patch_sa_sandbox.py`, `patch_sigabrt.py`, `patch_wsquartz.py`, `sha512probe.c`, `sha512ver.c`, `su1probe.c`, `usegreet.c`.
- Only in the repo: `cb_slots.s`, `cxx_bridge.cpp`, `eh_guard.ll`, `exc_front.defs`, `infoplist_reserve.bin`, `ls_gate_known.inc`, `native_door.ll`, `rf_host_extra.txt`, `swift_door.s`.

## Method

Comments (`/* */`, `//`) and whitespace were removed from both sides, the remaining lines compared with difflib, and a hunk kept only if it contains a line ending in `;`, `{` or `}`. A statement-level hunk can still be a rename or move; the top 10 were read by eye. The one-sentence descriptions of hunks 5 and 8 are inferred from the declarations and are marked as such.



## Engine sync series (offline) — patches, tests, and every real hunk

Patches: `~/Work/apple/b8/patches/engine-sync/NN-*.patch`, each against `source/interp` of this repo with the earlier ones applied
(`git apply --check` passes in order; run by `test_engine_sync.py` and `syntax-check.sh`).

| patch | what | tested by |
|---|---|---|
| 01 selector forwarder | patch B reused verbatim: selector table, `a2x_fwd_sret`, reads through the code view | `../test_b7b_4_fwd_sret.py` (8 arms) |
| 02 callback args 7 to 16 | window of 8 words from the native caller frame onto the arm64 stack; struct-return callbacks | not cut out: it runs inside the trampoline (register-level); covered only by the syntax-only compile and by R-run on a real callback with 9+ arguments (sharingd DNSServiceQueryRecordReply) |
| 03 swift door callee pop | the door reports the bytes a swifttailcc callee popped; the guest sp moves by the same amount | 7 arms on the `apop` arithmetic (cut from a64_rt.c) plus an assemble check of `swift_door.s`; the asm edit is `patch_dpop.py`'s, because the copy has no `swift_door.s` |
| 04 sandbox-check entitlement | `sbx_entitled()` reads the program's own signature; only a launchd child that carries the key is told it is sandboxed | 5 arms (csops stubbed) |
| 05 vproc and dsquery wrappers | two new wrapper files, routes in `rf_host_extra.txt`, `mkrftable.py` knows the new files, `rf_table.h` regenerated | regeneration equals the patched file, 3 routes present, count = unpatched count + 3 |
| 06 armident | `armident.c` (new, 623 lines), `exe_guest_wanted`, CPU-identity answer, added to both build scripts | syntax-only compile only |
| 07 responsibility after adopt | `a2x_fix_responsibility()`; the helper `a2xresp` is already referenced by `kit/system/install-system.sh` | 7 arms (dlsym, posix_spawn, task_info, waitpid stubbed) |
| 08 rip0 stack words | words around rsp written when the guest jumps to 0 | syntax-only compile only |
| 09 vararg lookup | `CFStringGetCString` looked up once, thread-safely | 6 arms |

Syntax-only compile for the mini (one command; works on a temp copy, applies the series, regenerates the three generated inputs, compiles all 27 sources of
`mkhost-mac3.sh` with the build's flags for the lab and the ship flavour; exit 0 means clean):

`bash ~/Work/apple/b8/patches/engine-sync/syntax-check.sh <b8/lib-cover checkout>`

Run on the laptop only as a dry run (it compiles nothing heavy): 54 compiles, 0 failed. Host arms: `python3 ~/Work/apple/b8/patches/engine-sync/test_engine_sync.py <checkout>` (all ok).

Counting: the stricter comparison used for this table (marker glyphs, comment text and string-leading spaces ignored) finds 66 real hunks, not 82: the other 16 were string labels in
`audit_abi.c`, `gss_abi.c`, `ls_gate.c`, `ws_quartz.c` and `kreq_auxkc.c` that only differ by a marker glyph. Of the 66: 34 ported, 8 skipped, 24 debug-only (not ported).
Where the repo is ahead of the copy the copy side was not taken. The copy's root files are covered in "Whole-copy comparison" (an earlier line here called them all folded in; that was wrong for `abi_siaccess.c`).

| hunk | patch | ported or skipped | why |
|---|---|---|---|
| a2xdispatch.c repo@53 copy@53 (+12/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| a2xdispatch.c repo@112 copy@124 (+8/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| a2xpre.c repo@66 copy@66 (+1/-5) | - | skipped | repo is ahead: it also starts a2xhost-cat directly; the copy only knows a2xhost |
| a2xpre.c repo@77 copy@73 (+0/-1) | - | skipped | repo is ahead: it sets A2X_ARGV_SHIFT, which the copy does not |
| a64_rt.c repo@438 copy@439 (+9/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| a64_rt.c repo@647 copy@657 (+7/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| a64_rt.c repo@765 copy@782 (+1/-1) | 03 | ported | door takes a pointer to report popped bytes |
| a64_rt.c repo@793 copy@810 (+2/-0) | 03 | ported | dpop/dprep declared |
| a64_rt.c repo@794 copy@813 (+2/-2) | 03 | ported | keeps whether the stack was prepared |
| a64_rt.c repo@798 copy@817 (+1/-1) | 03 | ported | relay path passes &dpop |
| a64_rt.c repo@800 copy@819 (+29/-1) | 03 | ported | plain path passes &dpop, then the guest sp moves by what the callee popped |
| abi_sbx.c repo@11 copy@11 (+1/-0) | 04 | ported | include for the entitlement reader |
| abi_sbx.c repo@12 copy@13 (+12/-0) | 04 | ported | sbx_entitled(): reads this program's own signature through csops |
| abi_sbx.c repo@25 copy@38 (+1/-1) | 04 | ported | only a launchd-started program that carries the app-sandbox key is told it is sandboxed |
| abi_spi.c repo@226 copy@226 (+0/-20) | - | skipped | the same wrapper exists in the copy as abi_siaccess.c (root, not interp); the repo's own in abi_spi.c is kept, see Whole-copy comparison |
| audit_abi.c repo@241 copy@241 (+1/-1) | - | skipped | test label text only (adds a date); no code |
| cb_host.c repo@75 copy@76 (+2/-0) | 02 | ported | cb_stk window of 8 words (arguments 9 to 16) |
| cb_host.c repo@97 copy@100 (+1/-0) | 02 | ported | prepare copies the window from the native caller frame |
| cb_host.c repo@138 copy@142 (+14/-0) | 02 | ported | window copied onto the arm64 stack at sp |
| cb_host.c repo@142 copy@160 (+24/-0) | 02 | ported | struct-return callbacks: result buffer to x8, arguments shifted (non-ship dprintf kept under #if !A2X_SHIP) |
| cb_host.c repo@153 copy@195 (+1/-0) | 02 | ported | stores the struct result back to the buffer and returns it in x0 |
| host.c repo@19 copy@20 (+2/-0) | 07 | ported | spawn.h and wait.h for the helper |
| host.c repo@1896 copy@1899 (+8/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@1930 copy@1941 (+10/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@1967 copy@1988 (+4/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@2094 copy@2119 (+8/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@2175 copy@2208 (+6/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@2333 copy@2372 (+10/-0) | 08 | ported | jump to address 0: 40 words around rsp and four registers go to the error fd |
| host.c repo@2407 copy@2456 (+7/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@2415 copy@2471 (+5/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@3321 copy@3382 (+4/-0) | 06 | ported | exe_guest_wanted(): arm64 slice of a fat bundle |
| host.c repo@3414 copy@3479 (+1/-1) | 06 | ported | nsb_guest_exe uses it |
| host.c repo@3622 copy@3687 (+1/-1) | 06 | ported | the executable-path check uses it |
| host.c repo@4058 copy@4123 (+41/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4082 copy@4188 (+94/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4083 copy@4283 (+12/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4115 copy@4327 (+5/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4129 copy@4346 (+9/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4134 copy@4360 (+3/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4151 copy@4380 (+2/-0) | 06 | ported | what-CPU questions from an arm64 program are answered as Apple silicon |
| host.c repo@4414 copy@4645 (+3/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4415 copy@4649 (+33/-0) | 07 | ported | a2x_fix_responsibility() (the #endif at the top of that hunk closes a debug block and is not ported) |
| host.c repo@4485 copy@4752 (+4/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4601 copy@4872 (+7/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4675 copy@4953 (+4/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| host.c repo@4823 copy@5105 (+7/-7) | - | skipped | repo is ahead (A2X_ARGV_SHIFT in main); the copy side is a lab-only bootstrap trace under #if !A2X_SHIP |
| host.c repo@4869 copy@5151 (+0/-10) | - | skipped | repo is ahead: it unsets CFProcessPath for programs this one starts |
| host.c repo@4954 copy@5226 (+2/-1) | 07 | ported | calls a2x_fix_responsibility() right after adopt |
| objc_bridge.c repo@45 copy@45 (+3/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| objc_bridge.c repo@1045 copy@1048 (+9/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| objc_bridge.c repo@1210 copy@1222 (+12/-0) | - | debug-only, not ported | inside `#if !A2X_SHIP`; the shipped build (build.sh ship sets A2X_SHIP=1) compiles none of it |
| objc_bridge.c repo@1819 copy@1843 (+2/-0) | 05 | ported | the vproc_swap_integer and DesktopServices wrappers are included here |
| objc_bridge.c repo@2191 copy@2217 (+66/-0) | 01 | ported | selector table and a2x_fwd_sret (patch B) |
| objc_bridge.c repo@2198 copy@2290 (+8/-2) | 01 | ported | records selector to IMP for the forwarder (patch B) |
| objc_bridge.c repo@2260 copy@2358 (+1/-1) | 01 | ported | probe reads through the code view (patch B) |
| objc_bridge.c repo@2263 copy@2361 (+1/-1) | 01 | ported | forwarder is used when rsi or rdx names the selector (patch B) |
| rf_table.h repo@432 copy@433 (+2/-0) | 05 | ported | generated: extern for the DesktopServices wrapper |
| rf_table.h repo@696 copy@699 (+1/-0) | 05 | ported | generated: extern for vproc_swap_integer |
| rf_table.h repo@1124 copy@1128 (+2/-0) | 05 | ported | generated: route rows |
| rf_table.h repo@1388 copy@1394 (+1/-0) | 05 | ported | generated: route row |
| rf_table.h repo@1389 copy@1396 (+1/-1) | 05 | ported | generated: count (regenerated, so it also gains the repo's own SIPersistentID route, which the checked-in file lacked) |
| vararg.c repo@135 copy@139 (+6/-3) | 09 | ported | CFStringGetCString looked up with an atomic load and store |
| vararg.c repo@139 copy@146 (+4/-1) | 09 | ported | uses the loaded pointer |
| vararg.c repo@143 copy@153 (+3/-13) | 09 | ported | restores the comment text the repo had folded into the call |
| vararg.c repo@367 copy@361 (+3/-1) | - | skipped | same row, moved: sandbox_check_by_audit_token sits in another place in the table; no code difference |
| vararg.c repo@371 copy@367 (+0/-8) | - | skipped | same row, moved (see above) |


## Whole-copy comparison (all 189 files of the copy, not only interp)

Every copy file was matched by name against every tracked file of this repo. 90 of 189 are interp files that also exist in the repo's interp (covered above); of the other 99, 6 are byte-identical to a repo file, 6 differ, 87 have no file of that name in the repo (about 33 of those 87 are copy-only files inside candidate/interp).

- **Differ (6), the translator is not the same code:** `candidate/arm2x86.py` vs `source/translator/arm2x86.py` (2,526 changed lines), `candidate/xlat2.py` (414), `candidate/xlat.py` (172), `candidate/ops/abigen/abi_gen.py` (10), `build.sh` vs `mac/build.sh`, and fixture `b17-outlined/host.c` (a fixture copy of host.c). The translator diffs were not classified in this round and are not in the sync series. They need their own pass, since the interp routes in `rf_table.h` come from `xlat2.py`.
- **Root-level one-off patchers (about 45 `patch_*.py` plus `apply_armident.py`):** the copy's `candidate/interp` already shows the result for the ones I checked by hand (resp, dpop, rip0, vproc, dsquery, armident, cb_arg78, sbxcheck). Not all were checked; the rest are listed as not verified.
- **`abi_siaccess.c` and `patch_siaccess.py` are the exception that matters:** the copy's `candidate/interp/objc_bridge.c` does not include `abi_siaccess.c` and its `rf_host_extra.txt` is absent, so as copied the candidate does not contain that route. Whether the shipped binary does cannot be told from these files (`srclist.txt`, which `build.sh` reads, is not in the copy).
- **The two wrappers compared** (copy `abi_si_CheckAccessAndScopesForOIDs` vs repo `abi_spi_SIPersistentIDStoreCheckAccessAndScopesForOIDs`): same shape. Both call the native function with x0-x7 plus the two one-byte flags read from `[sp]` and `[sp+1]`. Differences: (1) the copy types the last two parameters as `unsigned char` and the repo as `unsigned long`; on x86-64 the callee reads the flag from the low byte either way, so the call is equivalent; (2) the copy returns `(uint32_t)r` into x0 (the function returns `int`), the repo returns the full 64-bit register, so the repo can leave stale upper bits in x0 if the native function sets only `eax` (a callee that writes eax zero-extends, so in practice the same); (3) the repo has an `ARM2X86_TRACE_AUDIT` trace line. No port is needed; a one-line follow-up would be to narrow the repo's return to 32 bits. Neither wrapper was compiled or run against mds here.
- **Fixtures and probes with no repo counterpart (about 25 files under `candidate/fixtures` and `candidate/interp`):** tests and probes, not engine code.
