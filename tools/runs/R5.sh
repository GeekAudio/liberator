#!/bin/bash
# R5 AirDrop (rows B7B-7, CAR-B7-7).
# The part a program can read: sharingd keeps running and its log of the last 5 minutes has no crash exit and no
# "guest sp moved by" line (before the engine sync it died about every 9 s). The transfer itself needs an iPhone: send
# and receive one file, then give the result with NM_AIRDROP_RESULT=pass|fail (or rerun with --evaluate).
# On the PC, run it after nullmoth-setup.sh --itlwm on. Never restarts the machine and never touches boot files, kernel
# collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27. NM_WAIT (default 300) is how long sharingd is watched.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R5; ROWS="B7B-7 CAR-B7-7"

collect() {
    nm_save pid_before 'pgrep -x sharingd | head -1'
    sleep "${NM_WAIT:-300}"
    nm_save pid_after 'pgrep -x sharingd | head -1'
    nm_save sharingdlog "log show --last 6m --predicate 'process == \"sharingd\"' --style compact"
    nm_save loaded 'launchctl print system | grep -i sharingd | head -5'
}
evaluate() {
    local r why=""
    if ! nm_ok pid_before || ! nm_ok pid_after || [ ! -f "$EVID/sharingdlog.txt" ]; then nm_unknown_all "sharingd was not seen running before and after the wait"; return; fi
    [ "$(nm_val pid_before)" = "$(nm_val pid_after)" ] || why="$why sharingd restarted ($(nm_val pid_before) to $(nm_val pid_after));"
    nm_has sharingdlog 'exit(ed)? (status )?139|guest sp moved by|Segmentation fault' && why="$why sharingd log shows a crash or a stack move;"
    for r in $ROWS; do
        if [ -n "$why" ]; then nm_verdict FAIL "$r" "$why"
        elif [ "${NM_AIRDROP_RESULT:-}" = pass ]; then nm_verdict PASS "$r" "sharingd stayed up and the transfer worked both ways"
        elif [ "${NM_AIRDROP_RESULT:-}" = fail ]; then nm_verdict FAIL "$r" "sharingd stayed up but the transfer failed"
        else nm_verdict UNKNOWN "$r" "sharingd stayed up; the transfer needs an iPhone (set NM_AIRDROP_RESULT=pass|fail)"; fi
    done
}
selftest_pass() { export NM_AIRDROP_RESULT=pass; nm_put pid_before 812; nm_put pid_after 812; nm_put sharingdlog 'sharingd: started discovery'; }
selftest_fail() { export NM_AIRDROP_RESULT=pass; nm_put pid_before 812; nm_put pid_after 955; nm_put sharingdlog 'launchd: sharingd exited with status 139'; }
nm_main "$@"
