#!/bin/bash
# R8 the sweep right after the Mac Pro 27 boots with the synced engine and the staged Wi-Fi stack
# (rows B7B-21, CAR-B7-21, CAR-MP-CAT, CAR-MP-PHONE, CAR-MP-STORM).
#   CAR-MP-CAT    windows of the processes the Catalyst host (a2xhost-cat) runs: NM_EXPECT_WINDOWS or more (default 14)
#   CAR-MP-STORM  log message rate of runningboardd, launchd and logd over NM_WAIT seconds (default 600): under 50 a second.
#                 The parse assumes `log stats --per-process` prints the process name then its count; if it does not, the
#                 row reads UNKNOWN and the raw output is in the evidence folder.
#   CAR-MP-PHONE  no Phone crash report since the boot
#   B7B-21, CAR-B7-21  the Broadcom Wi-Fi interface is listed and up in ifconfig; NM_INSTALL_SYSTEM (path to
#                 install-system.sh) adds its `verify` run
# The restart itself is the owner's and is not done here; this script only reads. Never restarts the machine and never
# touches boot files, kernel collections or startup kexts. No screen capture.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R8; ROWS="B7B-21 CAR-B7-21 CAR-MP-CAT CAR-MP-PHONE CAR-MP-STORM"
STORM_PROCS="runningboardd launchd logd"

collect() {
    local wait=${NM_WAIT:-600}
    nm_save cat_pids "ps -axo pid=,command= | grep a2xhost-cat | grep -v grep | awk '{print \$1}'"
    nm_save_stdin wins "$(dirname "$0")/wins.js" 'osascript -l JavaScript -'
    nm_save stats_before 'log stats --per-process'
    nm_put stats_seconds "$wait"
    sleep "$wait"
    nm_save stats_after 'log stats --per-process'
    nm_save wifi 'p=$(networksetup -listallhardwareports | grep -A1 "Hardware Port: Wi-Fi" | grep Device | awk "{print \$2}"); echo "port $p"; ifconfig -l; ifconfig "$p" 2>&1 | head -4'
    nm_save phone "find \"\$HOME/Library/Logs/DiagnosticReports\" /Library/Logs/DiagnosticReports -name 'Phone*' -mmin -$((wait / 60 + 90)) 2>/dev/null | head -10"
    if [ -n "${NM_INSTALL_SYSTEM:-}" ]; then nm_save verify "'$NM_INSTALL_SYSTEM' verify"; fi
}
count_of() {    # count_of <file> <process>: the first integer after the process name, or empty
    awk -v p="$2" '$1 == p {for (i = 2; i <= NF; i++) if ($i ~ /^[0-9]+$/) {print $i; exit}}' "$EVID/$1.txt" 2>/dev/null
}
evaluate() {
    local n w rate bad="" p a b secs port
    # Catalyst windows
    if nm_ok cat_pids && nm_ok wins; then
        w=$(awk -F'\t' 'NR == FNR {pid[$1] = 1; next} ($1 in pid) {n += $3} END {print n + 0}' "$EVID/cat_pids.txt" "$EVID/wins.txt")
        if [ "$w" -ge "${NM_EXPECT_WINDOWS:-14}" ]; then nm_verdict PASS CAR-MP-CAT "$w Catalyst window(s), expected ${NM_EXPECT_WINDOWS:-14} or more"
        else nm_verdict FAIL CAR-MP-CAT "$w Catalyst window(s), expected ${NM_EXPECT_WINDOWS:-14}"; fi
    else nm_verdict UNKNOWN CAR-MP-CAT "no Catalyst host process or window list was read"; fi
    # message rate
    secs=$(nm_val stats_seconds)
    for p in $STORM_PROCS; do
        a=$(count_of stats_before "$p"); b=$(count_of stats_after "$p")
        if [ -z "$a" ] || [ -z "$b" ] || [ -z "$secs" ]; then bad="unparsed"; break; fi
        rate=$(( (b - a) / secs )); [ "$rate" -lt 50 ] || bad="$bad $p=${rate}/s"
        n="$n $p=${rate}/s"
    done
    if [ "$bad" = unparsed ]; then nm_verdict UNKNOWN CAR-MP-STORM "could not read the per-process counts from log stats"
    elif [ -n "$bad" ]; then nm_verdict FAIL CAR-MP-STORM "over 50 a second:$bad"
    else nm_verdict PASS CAR-MP-STORM "rates:$n"; fi
    # Phone
    if [ -f "$EVID/phone.rc" ]; then
        if [ -s "$EVID/phone.txt" ]; then nm_verdict FAIL CAR-MP-PHONE "Phone crash report: $(nm_first_line "$EVID/phone.txt")"
        else nm_verdict PASS CAR-MP-PHONE "no Phone crash report since boot"; fi
    else nm_verdict UNKNOWN CAR-MP-PHONE "the report folders were not read"; fi
    # Wi-Fi
    for r in B7B-21 CAR-B7-21; do
        if ! nm_ok wifi; then nm_verdict UNKNOWN "$r" "the Wi-Fi interface list was not read"; continue; fi
        port=$(sed -n 's/^port //p' "$EVID/wifi.txt" | head -n 1)
        if [ -n "$port" ] && grep -Ewq "$port" <(sed -n '2p' "$EVID/wifi.txt") && { [ ! -f "$EVID/verify.rc" ] || [ "$(cat "$EVID/verify.rc")" = 0 ]; }; then
            nm_verdict PASS "$r" "Wi-Fi interface $port is listed${NM_INSTALL_SYSTEM:+, install-system.sh verify clean}"
        else nm_verdict FAIL "$r" "no Wi-Fi interface in ifconfig (port '${port:-none}') or install-system.sh verify failed"; fi
    done
}
selftest_pass() {
    nm_put cat_pids "$(printf '101\n102')"; nm_put wins "$(printf '101\tA\t7\n102\tB\t7\n9\tFinder\t3')"
    nm_put stats_seconds 600
    nm_put stats_before "$(printf '  runningboardd   1000\n  launchd   2000\n  logd   3000')"
    nm_put stats_after "$(printf '  runningboardd   7000\n  launchd   8000\n  logd   9000')"
    nm_put wifi "$(printf 'port en1\nen0 en1 lo0\nen1: flags=8863<UP>')"; : > "$EVID/phone.txt"; echo 0 > "$EVID/phone.rc"
}
selftest_fail() {
    nm_put cat_pids 101; nm_put wins "$(printf '101\tA\t3')"
    nm_put stats_seconds 600
    nm_put stats_before "$(printf '  runningboardd   1000\n  launchd   2000\n  logd   3000')"
    nm_put stats_after "$(printf '  runningboardd   301000\n  launchd   8000\n  logd   9000')"
    nm_put wifi "$(printf 'port \nen0 lo0')"; nm_put phone '~/Library/Logs/DiagnosticReports/Phone-2026.ips'
}
nm_main "$@"
