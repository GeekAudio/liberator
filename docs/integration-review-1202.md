# Integration merge review (967cd51, aa869b2, 13fcf63)

Read-only review of the conflict resolutions on b8/integration. For every conflicted file each side's added lines were
compared with the merge result (lines a side added that are absent from the result), then the full test tree of 13fcf63
was exported with `git archive` and run (1838 tests: 8 failures, 5 errors; the git-dependent ones are noted below). These numbers are from a laptop run,
superseded by the mini run.
Parents: aa869b2 = 967cd51 + 32958b7 (clean); 13fcf63 = aa869b2 + ebb599b (cover).

## 967cd51 (gate): no conflicted files. Clean.

## Findings that need a fix

1. **Cover's MT7925 notice is unreachable; two tests assert the clean side's old notice.** Both 13fcf63 and aa869b2 carry
   the in-development branch (`p1401/netsupport.py:231-233` in aa869b2, `:234-236` in 13fcf63) ahead of the cover branch
   (`:237-247`). `MT76_PORT_IDS` holds 14C3-7925, 14C3-0717 and 14C3-0616, so the WTLWireless / AX210 / Boingo text is
   dead for every id it was written for. Cover lost. Four tests fail on 13fcf63 for that reason:
   `tests/test_netsupport.py:290` (WTLWireless), `:297` (Intel AX210), `tests/test_unsupported_routes.py:55` (AX200) and
   `:84` (a notice with no route word). They pass on aa869b2 with the older tests. One side's notice must win; the other
   side's tests then change.
2. **13 test files keep the old per-test driver lookup beside the new helper.** In aa869b2 and 13fcf63 each of
   `mac/tools/test_{app_scripts_executable,card_support,checksum_strict,copy_retry_log,gpu_test,install_stale_guard,
   removal_preflight,remove_entry,runtime_minimum,security_hardening,support_install,support_recovery,uninstall_sip}.py`
   has the old `DRV = _pl.Path(_os.environ.get("NULLMOTH_DRIVER")...` block (line 7 to 21 depending on file) followed by
   the gate's `import driver_tree` lines. Gate lost: the old block still runs first, so the helper's wrong-tree refusal
   never fires, and `tests/test_driver_tree_guard.py:67` fails with all 13 names. Fix: delete the old block and its SKIP
   exit in each file (967cd51 has the right form, for example `mac/tools/test_uninstall_sip.py` lines 11-14).
3. **`mac/Sources/ReachedDesktop.swift:291-299` reports the DSP-mode audio function twice.** Clean added
   "DSP-mode functions ... (class 0401)", cover added "DSP-mode audio function (class 0401)", and the merge kept both,
   so the line carries the same id twice. `mac/tools/test_reached_desktop.py:450` (h_dsp) expects clean's string only,
   and cover's arm (g) with `h_sof` is gone. UNVERIFIED by a Swift run (I did not compile). Keep one, restore arm (g)
   or drop it with the code.
4. **`tools/gen_components.py` is gone but `tools/README.md:50` still documents it.** It was added by 32958b7 and is
   absent in aa869b2 and 13fcf63. Nothing else calls it (grep of tools, tests, p1401, DEVELOPING.md found only the
   README). `p1401/components.json` has no generator now. Either restore the file or remove the README line.
5. **`tools/README.md` does not list five scripts**, so `tests/test_housekeeping_docs.py` (tools index) fails:
   `cpu-census.sh`, `cpu-census-where.sh`, `n5-census.py`, `gen_legacy_fw_manifest.py`, `driver_tree.py`. Each came from a
   different branch; no conflict, so nobody added the lines.

## Dropped on purpose, but confirm

- `p1401/amd_gpu.py`, `policy.py`, `engine.py`, `efi_rules.json`: the result is cover's design (only 699F to 67FF; the RX
  6650 XT is left alone because ten field machines show Metal). What lost is clean's 73EF to 73FF spoof,
  `amd_gpu.spoof_notes` and its call at `engine.py:963`, and `tests/test_amd_spoof.py` lines 72-82. No caller of
  `spoof_notes`, `SPOOF_NOTE` or the three-argument `_apply_amd_spoof` is left, and the AMD tests pass (34 of 34).
  Say so if the notice to the user of a spoofed card was wanted.
- `mac/Resources/nullmoth-setup.sh`: clean's pinned WhateverXe 0.4.5 package block (XPKG_URL, XPKG_SHA, XG) was replaced by
  cover's newer 0.8.7 handling; `tests/test_xe_whateverxe.py` passes.

## Checked and fine

- `mac/Sources/*`: build.sh lists every Swift file and every listed file exists in both merges; no top-level name is
  defined twice. Gate's `timedSession` replaced every `URLSession.shared` call in aa869b2 (`App+Update.swift:48,55,293`,
  `Net.swift:9`); `ReportUpload.swift` lost only header comments (its code uses no WebKit or UTType). The three
  removed asserts in `tests/test_style_and_ci.py` are the old main.swift paths and now read Net.swift. Clean.
- Clean (no loss found): DEVELOPING.md, NOTICE.md (both merges), kit/driver_apple/install-apple.sh,
  kit/laydown/make-kernel-collections.sh, mac/Resources/index.html and app.js, App+Update.swift, ArmApps.swift,
  Net.swift, TesterLane.swift, mac/build.sh, mac/Sources/main.swift, mac/tools/test_arm_apps.py,
  test_card_support.py, test_checksum_strict.py, test_copy_retry_log.py, test_gpu_test.py, test_install_stale_guard.py,
  test_removal_preflight.py, test_remove_entry.py, test_runtime_minimum.py, test_security_hardening.py,
  test_support_install.py, test_support_recovery.py, test_uninstall_sip.py (the last 13 apart from item 2),
  p1401/engine.py, licenses.json, community.py, unsupported.py, tests/test_driver_optins_have_a_home.py,
  test_finish_setup.py, test_style_and_ci.py, test_intel_gpu.py, test_amd_gpu.py, test_amd_device_id_spoof.py,
  test_amd_spoof.py, tools/build/windows_release.py, windows/App/MainForm.cs, docs/COMMUNITY-DRIVERS.md.

## Not checked

- No Swift compile and no Windows build. The other failures in the full run (`test_curl_timeouts` x3,
  `test_picker_visible`, `test_windows_packaging`, `test_rtw89_compat_patch9`, `test_finish_setup` 28-stick control)
  call `git` inside the exported tree, which has no `.git`; I did not re-run them in the worktree, so they are UNKNOWN
  rather than clean. The integration worktree currently shows unresolved files from a later merge (NOTICE.md,
  p1401/components.json), so it was not used to run tests.
