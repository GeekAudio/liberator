#!/bin/bash
# R2 faults from four daemons on the Mac Pro 27 (row BRD-S2).
# Counts fault-level log messages of hybridsearchd, iconservicesagent, bluetoothd and kernelmanagerd over the last hour
# and keeps the first fault line of each. Read-only. Never restarts the machine and never touches boot files, kernel
# collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R2; ROWS="BRD-S2"
PROCS="hybridsearchd iconservicesagent bluetoothd kernelmanagerd"

collect() {
    local p
    nm_save logalive "log show --last 5m --style compact | head -5 | wc -l | tr -d ' '"   # control: the log answers at all
    for p in $PROCS; do
        nm_save "fault_$p" "log show --last 1h --predicate 'process == \"$p\" AND messageType == fault' --style compact | grep -v '^Timestamp' | grep -v '^---' | head -50"
    done
}
evaluate() {
    local p bad="" n
    [ "$(nm_val logalive)" -gt 0 ] 2>/dev/null || { nm_verdict UNKNOWN BRD-S2 "the log returned nothing at all, so an empty fault list proves nothing"; return; }
    for p in $PROCS; do
        [ -f "$EVID/fault_$p.rc" ] || { nm_verdict UNKNOWN BRD-S2 "no log answer for $p"; return; }
        n=$(grep -c . "$EVID/fault_$p.txt")
        [ "$n" -gt 0 ] && bad="$bad $p($n: $(nm_first_line "$EVID/fault_$p.txt"));"
    done
    if [ -z "$bad" ]; then nm_verdict PASS BRD-S2 "0 faults from the four daemons in the last hour"
    else nm_verdict FAIL BRD-S2 "faults:$bad"; fi
}
selftest_pass() { local p; nm_put logalive 5; for p in $PROCS; do : > "$EVID/fault_$p.txt"; echo 0 > "$EVID/fault_$p.rc"; done; }
selftest_fail() { selftest_pass; nm_put fault_bluetoothd '2026-12-02 bluetoothd: fault in XPC handler'; }
nm_main "$@"
