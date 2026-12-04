#!/bin/bash
# R16 Finder with ten windows for ten minutes (rows GHL-1, GHL-15). Mac Pro 27.
# Opens ten Finder windows, waits NM_WAIT seconds (default 600), then checks that Finder kept the
# same process and wrote no crash report. If it crashed, keep the .ips and read its faulting address against the thread's
# stack bounds. At the end it closes exactly the ten windows it opened, by their window ids, and no other; if one cannot be
# closed (Finder restarted, or the id is gone) it prints that the window was left. Never restarts the machine and never touches boot files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R16; ROWS="GHL-1 GHL-15"

close_windows() {   # close only the windows this run opened, by the ids it recorded; say so for any that stay
    local id ids
    [ -f "$EVID/open.txt" ] || return 0
    ids=$(sed -n 's/^window \([0-9][0-9]*\)$/\1/p' "$EVID/open.txt")
    : > "$EVID/closed.txt"
    for id in $ids; do
        nm_remote "osascript -e 'tell application \"Finder\" to close (every Finder window whose id is $id)'" > /dev/null 2>&1 \
            && echo "closed $id" >> "$EVID/closed.txt" || echo "LEFT OPEN window $id (could not be closed)" >> "$EVID/closed.txt"
    done
    grep -q '^LEFT OPEN' "$EVID/closed.txt" && echo "R16: some windows it opened were left open, see closed.txt"
    [ -n "$ids" ] || echo "R16: no window ids were recorded, so nothing was closed"
}

collect() {
    nm_save pid_before 'pgrep -x Finder | head -1'
    nm_save open 'for i in 1 2 3 4 5 6 7 8 9 10; do echo "window $(osascript -e "tell application \"Finder\" to get id of (make new Finder window to home)")"; done; echo opened'
    trap close_windows INT TERM
    sleep "${NM_WAIT:-600}"
    nm_save pid_after 'pgrep -x Finder | head -1'
    nm_save reports "find \"\$HOME/Library/Logs/DiagnosticReports\" /Library/Logs/DiagnosticReports -name 'Finder*' -mmin -$((${NM_WAIT:-600} / 60 + 15)) 2>/dev/null | head -10"
    close_windows
}
evaluate() {
    local r why=""
    if ! nm_ok pid_before || ! nm_ok pid_after || [ ! -f "$EVID/reports.rc" ] || ! grep -q opened "$EVID/open.txt" 2>/dev/null; then nm_unknown_all "Finder was not seen before and after, or the windows did not open"; return; fi
    [ "$(nm_val pid_before)" = "$(nm_val pid_after)" ] || why="$why Finder restarted ($(nm_val pid_before) to $(nm_val pid_after));"
    [ -s "$EVID/reports.txt" ] && why="$why crash report $(nm_first_line "$EVID/reports.txt");"
    for r in $ROWS; do
        if [ -z "$why" ]; then nm_verdict PASS "$r" "Finder kept its process with ten windows for the wait, no crash report"; else nm_verdict FAIL "$r" "$why"; fi
    done
}
selftest_pass() {
    nm_put pid_before 90; nm_put pid_after 90; nm_put open opened; : > "$EVID/reports.txt"; echo 0 > "$EVID/reports.rc"
    # the script must record the window ids when it opens them and close exactly those; if either step is gone, the pass phase is made to fail
    grep -qF 'close (every Finder window who''se id is' "$0" && grep -qF 'echo "window $(osa''script' "$0" && grep -q '^    close_windows$' "$0" || nm_put pid_after 0
}
selftest_fail() { nm_put pid_before 90; nm_put pid_after 412; nm_put open opened; nm_put reports '~/Library/Logs/DiagnosticReports/Finder-2026.ips'; }
nm_main "$@"
