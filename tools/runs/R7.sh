#!/bin/bash
# R7 Intel iGPU on a hybrid laptop or an Intel-display PC (rows B7B-10, B7B-S3).
# Reads the newest reached-desktop.txt report on the target (NM_REPORT names one) and checks that its "display adapters:"
# line shows an Intel adapter (8086) as "driver attached". Run it after the build was installed with --hybrid copy on the
# laptop and the Mac reached its desktop. Read-only. Never restarts the machine and never touches boot files, kernel
# collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R7; ROWS="B7B-10 B7B-S3"

collect() { nm_save_report; nm_save gpus 'system_profiler SPDisplaysDataType | head -60'; }
evaluate() {
    local r line
    if ! nm_ok report; then nm_unknown_all "no reached-desktop report was found on the target"; return; fi
    line=$(grep '^display adapters:' "$EVID/report.txt" | head -n 1)
    for r in $ROWS; do
        if [ -z "$line" ]; then nm_verdict UNKNOWN "$r" "the report has no display adapters line (it was written by an older build)"
        elif echo "$line" | grep -Eq '8086:[0-9A-Fa-f]{4} \(driver attached'; then nm_verdict PASS "$r" "$line"
        else nm_verdict FAIL "$r" "no Intel adapter with a driver attached: $line"; fi
    done
}
selftest_pass() { nm_put report "$(printf 'start: ok\ndisplay adapters: 8086:46A6 (driver attached: NMXGPU), 10DE:2520 (nothing attached)')"; }
selftest_fail() { nm_put report "$(printf 'start: ok\ndisplay adapters: 8086:46A6 (nothing attached)')"; }
nm_main "$@"
