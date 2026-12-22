#!/bin/bash
# R3 Weather draws and does not crash (rows B7B-4, CAR-B7-4). Run on the Mac Pro 27, and again on the PC inside R10.
# Opens Weather, waits, then checks it is still running, has a window, and left no crash report. That the window shows
# data cannot be read by a program: look at it and rerun the evaluation with NM_WEATHER_DRAWS=yes (or no):
#   NM_WEATHER_DRAWS=yes tools/runs/R3.sh --evaluate <evidence folder>
# Never restarts the machine and never touches boot files, kernel collections or startup kexts. No screen capture.
# Needs: NM_TARGET, NM_EXPECT_OS=27. NM_WAIT (default 25) is the seconds Weather gets to draw.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R3; ROWS="B7B-4 CAR-B7-4"

collect() {
    nm_save open "open -a Weather; sleep ${NM_WAIT:-25}; echo opened"
    nm_save pid 'pgrep -x Weather | head -1'
    nm_save_stdin wins "$(dirname "$0")/wins.js" 'osascript -l JavaScript -'
    nm_save reports "find \"\$HOME/Library/Logs/DiagnosticReports\" /Library/Logs/DiagnosticReports -name 'Weather*' -mmin -10 2>/dev/null | head -10"
}
evaluate() {
    local r why="" w
    if ! nm_ok wins; then for r in $ROWS; do nm_verdict UNKNOWN "$r" "the window list could not be read"; done; return; fi
    w=$(awk -F'\t' '$2 == "Weather" {n += $3} END {print n + 0}' "$EVID/wins.txt")
    [ -s "$EVID/pid.txt" ] || why="$why Weather is not running;"
    [ -s "$EVID/reports.txt" ] && why="$why crash report $(nm_first_line "$EVID/reports.txt");"
    [ "$w" -gt 0 ] || why="$why no Weather window;"
    for r in $ROWS; do
        if [ -n "$why" ]; then nm_verdict FAIL "$r" "$why"
        elif [ "${NM_WEATHER_DRAWS:-}" = yes ]; then nm_verdict PASS "$r" "running, $w window(s), no crash report, and the window draws data"
        elif [ "${NM_WEATHER_DRAWS:-}" = no ]; then nm_verdict FAIL "$r" "running with $w window(s) but it does not draw data"
        else nm_verdict UNKNOWN "$r" "running, $w window(s), no crash report; whether it draws data needs a person (set NM_WEATHER_DRAWS=yes|no)"; fi
    done
}
selftest_pass() { export NM_WEATHER_DRAWS=yes; nm_put pid 4321; nm_put wins "$(printf '4321\tWeather\t1\n77\tFinder\t2')"; : > "$EVID/reports.txt"; echo 0 > "$EVID/reports.rc"; }
selftest_fail() { export NM_WEATHER_DRAWS=yes; : > "$EVID/pid.txt"; nm_put wins "$(printf '77\tFinder\t2')"; nm_put reports '~/Library/Logs/DiagnosticReports/Weather-2026.ips'; }
nm_main "$@"
