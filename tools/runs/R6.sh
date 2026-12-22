#!/bin/bash
# R6 Apple Intelligence on a 27 install (rows B7B-8, CAR-B7-8).
# Keeps the eligibility lines of the last hour of the log and the macOS build. Whether Settings > Apple Intelligence & Siri
# shows the toggle is for a person to look at: give NM_AI_TOGGLE=present|absent (or rerun with --evaluate).
# Never restarts the machine and never touches boot files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R6; ROWS="B7B-8 CAR-B7-8"

collect() {
    nm_save build 'sw_vers'
    nm_save eligibility "log show --last 1h --predicate 'eventMessage CONTAINS[c] \"eligib\"' --style compact | grep -v '^Timestamp' | head -200"
}
evaluate() {
    local r first
    if ! nm_ok build; then nm_unknown_all "no build information was collected"; return; fi
    first=$(grep -Ei 'ineligible|not eligible|unsupported|fail' "$EVID/eligibility.txt" 2>/dev/null | head -n 1 | cut -c1-160)
    for r in $ROWS; do
        case "${NM_AI_TOGGLE:-}" in
            present) nm_verdict PASS "$r" "the Apple Intelligence toggle is present";;
            absent)  nm_verdict FAIL "$r" "no toggle; first eligibility line that names a failure: ${first:-none in the log}";;
            *)       nm_verdict UNKNOWN "$r" "look at Settings > Apple Intelligence & Siri and set NM_AI_TOGGLE=present|absent; first failure line: ${first:-none}";;
        esac
    done
}
selftest_pass() { export NM_AI_TOGGLE=present; nm_put build 'ProductVersion: 27.0'; nm_put eligibility 'eligibilityd: ok'; }
selftest_fail() { export NM_AI_TOGGLE=absent; nm_put build 'ProductVersion: 27.0'; nm_put eligibility 'eligibilityd: device not eligible (region)'; }
nm_main "$@"
