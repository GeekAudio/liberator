#!/bin/bash
# R10 the final app and kit, end to end on the PC (rows B7B-15, and the repeats B7B-4, CAR-B7-4, B7B-5, CAR-B7-5).
# Checks that the Mac reached its desktop and that the reached-desktop report's start line says healthy
# (NM_HEALTHY_RE, default "healthy"), then runs R3 (Weather) and R4 (browsers) again on the same machine and passes their
# verdicts through. This is the release check, so run it last. Read-only; never restarts the machine and never touches boot
# files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27 (and NM_EXPECT_BUILD if the build is pinned). NM_WEATHER_DRAWS as for R3.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R10; ROWS="B7B-15 B7B-4 CAR-B7-4 B7B-5 CAR-B7-5"

collect() {
    nm_save_report
    nm_save desktop 'pgrep -x WindowServer | head -1; pgrep -x Dock | head -1'
    NM_EVIDENCE_ROOT="$EVID" bash "$(dirname "$0")/R3.sh" > "$EVID/sub_R3.txt" 2>&1
    NM_EVIDENCE_ROOT="$EVID" bash "$(dirname "$0")/R4.sh" > "$EVID/sub_R4.txt" 2>&1
}
pass_through() {    # pass_through <row> <sub file>: the verdict the repeat run gave this row
    local line; line=$(grep "^[A-Z]* $1 " "$EVID/$2.txt" 2>/dev/null | head -n 1)
    if [ -n "$line" ]; then nm_verdict "${line%% *}" "$1" "(repeat) ${line#* $1 }"; else nm_verdict UNKNOWN "$1" "the repeat run printed nothing for this row"; fi
}
evaluate() {
    local start
    if ! nm_ok report || ! nm_ok desktop; then nm_verdict UNKNOWN B7B-15 "no report or no desktop processes were read"
    else
        start=$(grep -Ei "${NM_HEALTHY_RE:-healthy}" "$EVID/report.txt" | head -n 1 | cut -c1-120)
        if [ -n "$start" ] && [ "$(grep -c . "$EVID/desktop.txt")" -ge 2 ]; then nm_verdict PASS B7B-15 "desktop up; report says: $start"
        else nm_verdict FAIL B7B-15 "desktop processes: $(grep -c . "$EVID/desktop.txt"); healthy line: ${start:-none}"; fi
    fi
    pass_through B7B-4 sub_R3; pass_through CAR-B7-4 sub_R3; pass_through B7B-5 sub_R4; pass_through CAR-B7-5 sub_R4
}
selftest_pass() {
    nm_put report 'start: healthy, desktop reached'; nm_put desktop "$(printf '300\n310')"
    nm_put sub_R3 "$(printf 'PASS B7B-4 ok\nPASS CAR-B7-4 ok')"; nm_put sub_R4 "$(printf 'PASS B7B-5 ok\nPASS CAR-B7-5 ok')"
}
selftest_fail() {
    nm_put report 'start: the driver switched itself off'; nm_put desktop '300'
    nm_put sub_R3 "$(printf 'FAIL B7B-4 x\nFAIL CAR-B7-4 x')"; nm_put sub_R4 "$(printf 'FAIL B7B-5 x\nFAIL CAR-B7-5 x')"
}
nm_main "$@"
