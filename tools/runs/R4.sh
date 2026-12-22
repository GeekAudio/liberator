#!/bin/bash
# R4 browsers open a window (rows B7B-5, CAR-B7-5). Run on the Mac Pro 27, and again on the PC inside R10.
# Opens Safari, Google Chrome and Firefox once each (the ones installed) and counts each one's windows. A browser that is
# not installed is recorded as such, not failed; Safari must be there.
# Never restarts the machine and never touches boot files, kernel collections or startup kexts. No screen capture.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R4; ROWS="B7B-5 CAR-B7-5"

collect() {
    nm_save open 'for a in "Safari" "Google Chrome" "Firefox"; do if [ -d "/Applications/$a.app" ]; then echo "$a installed"; open -a "$a"; else echo "$a missing"; fi; done; sleep 15'
    nm_save_stdin wins "$(dirname "$0")/wins.js" 'osascript -l JavaScript -'
}
evaluate() {
    local r why="" a seen="" n
    if ! nm_ok open || ! nm_ok wins; then nm_unknown_all "no browser evidence was collected"; return; fi
    grep -q '^Safari installed' "$EVID/open.txt" || why="Safari is not installed;"
    for a in Safari "Google Chrome" Firefox; do
        grep -q "^$a installed" "$EVID/open.txt" || continue
        n=$(awk -F'\t' -v app="$a" '$2 == app {c += $3} END {print c + 0}' "$EVID/wins.txt")
        seen="$seen $a=$n"
        [ "$n" -gt 0 ] || why="$why $a has no window;"
    done
    for r in $ROWS; do
        if [ -n "$why" ]; then nm_verdict FAIL "$r" "$why (windows:$seen)"; else nm_verdict PASS "$r" "every installed browser has a window (windows:$seen)"; fi
    done
}
selftest_pass() { nm_put open "$(printf 'Safari installed\nGoogle Chrome missing\nFirefox installed')"; nm_put wins "$(printf '10\tSafari\t1\n11\tFirefox\t2')"; }
selftest_fail() { nm_put open "$(printf 'Safari installed\nGoogle Chrome installed\nFirefox missing')"; nm_put wins "$(printf '10\tSafari\t1')"; }
nm_main "$@"
