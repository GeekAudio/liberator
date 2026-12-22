#!/bin/bash
# R15 an Apple point update on a 27 install (row CAR-B7-1). Two sittings with the owner's update in between.
#   NM_PHASE=before  records the build, the update history and the available updates, then stops: UNKNOWN.
#   (the owner installs ONE real point update through System Settings; this script never installs or restarts anything)
#   NM_PHASE=after NM_BEFORE_DIR=<the before evidence folder> checks the build changed, the update history has the new
#   entry, the desktop is up and the boot log has no panic line.
# Read-only. Never restarts the machine and never touches boot files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27 (the major version stays 27), NM_PHASE.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R15; ROWS="CAR-B7-1"

collect() {
    case "${NM_PHASE:-}" in before|after) ;; *) nm_die "set NM_PHASE=before or after";; esac
    nm_save build 'sw_vers -buildVersion'
    nm_save history 'softwareupdate --history'
    nm_save available 'softwareupdate -l 2>&1'
    nm_save desktop 'pgrep -x WindowServer | head -1'
    nm_put phase "$NM_PHASE"
    if [ "$NM_PHASE" = after ]; then
        [ -f "${NM_BEFORE_DIR:-/nonexistent}/build.txt" ] || nm_die "after needs NM_BEFORE_DIR, the evidence folder of the before run"
        cp "$NM_BEFORE_DIR/build.txt" "$EVID/before_build.txt"; cp "$NM_BEFORE_DIR/history.txt" "$EVID/before_history.txt"
        nm_save bootlog "log show --last boot --predicate 'eventMessage CONTAINS[c] \"panic\"' --style compact | head -20"
    fi
}
evaluate() {
    local b a
    if [ "$(nm_val phase)" != after ] || [ ! -f "$EVID/before_build.txt" ]; then nm_verdict UNKNOWN CAR-B7-1 "before the update: build $(nm_val build) recorded; install one update, then run with NM_PHASE=after"; return; fi
    b=$(nm_val before_build); a=$(nm_val build)
    if ! nm_ok build || ! nm_ok desktop; then nm_verdict FAIL CAR-B7-1 "after the update the desktop is not up or the build is unreadable"
    elif [ "$a" = "$b" ]; then nm_verdict FAIL CAR-B7-1 "the build did not change ($a)"
    elif cmp -s "$EVID/history.txt" "$EVID/before_history.txt"; then nm_verdict FAIL CAR-B7-1 "the build changed ($b to $a) but the update history did not, so it did not come through Apple's update service"
    elif grep -qi 'panic' "$EVID/bootlog.txt" 2>/dev/null && [ -s "$EVID/bootlog.txt" ]; then nm_verdict FAIL CAR-B7-1 "panic text in the boot log: $(nm_first_line "$EVID/bootlog.txt")"
    else nm_verdict PASS CAR-B7-1 "update came through the update service ($b to $a), desktop up, no panic line"; fi
}
selftest_pass() { nm_put phase after; nm_put build 25A5349b; nm_put before_build 25A5338a; nm_put history 'macOS 27.0.1 installed'; nm_put before_history 'macOS 27.0'; nm_put desktop 300; : > "$EVID/bootlog.txt"; echo 0 > "$EVID/bootlog.rc"; }
selftest_fail() { nm_put phase after; nm_put build 25A5338a; nm_put before_build 25A5338a; nm_put history 'macOS 27.0'; nm_put before_history 'macOS 27.0'; nm_put desktop 300; }
nm_main "$@"
