#!/bin/bash
# R1 Spotlight on the Mac Pro 27 (rows BRD-S1, B7B-3).
# Rebuilds the Spotlight index, waits, and checks that file-name search finds Safari, that its metadata reads, and that
# mds logged neither "Permission for 0 items" nor a fault report. Read-only apart from the index rebuild the plan asks for.
# Never restarts the machine and never touches boot files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27. NM_WAIT (default 600) is how long to wait for the first hit.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R1; ROWS="BRD-S1 B7B-3"

collect() {
    nm_save mdutil 'sudo -n mdutil -E / 2>&1'
    local t=0 n=0 first=none wait=${NM_WAIT:-600}
    while [ "$t" -le "$wait" ]; do
        n=$(nm_remote 'mdfind -name Safari | wc -l' | tr -d ' ')
        if [ "${n:-0}" -gt 0 ] 2>/dev/null; then first=$t; break; fi
        sleep 30; t=$((t + 30))
    done
    nm_put count "${n:-0}"; nm_put first_hit_seconds "$first"
    nm_save mdls 'mdls -name kMDItemFSName /Applications/Safari.app'
    nm_save mdslog "log show --last 30m --predicate 'process == \"mds\"' --style compact"
    nm_save mdsreports "find \"\$HOME/Library/Logs/DiagnosticReports\" /Library/Logs/DiagnosticReports -name 'mds*' -mmin -$((wait / 60 + 30)) 2>/dev/null | head -20"
}

evaluate() {
    if ! nm_ok mdls || [ -z "$(nm_val count)" ]; then nm_unknown_all "no Spotlight evidence was collected"; return; fi
    local cnt first why=""
    cnt=$(nm_val count); first=$(nm_val first_hit_seconds)
    [ "$cnt" -gt 0 ] 2>/dev/null || why="$why file-name search finds nothing;"
    nm_has mdls 'kMDItemFSName *= *"' || why="$why metadata reads null;"
    nm_has mdslog 'Permission for 0 items' && why="$why mds logged Permission for 0 items;"
    [ -s "$EVID/mdsreports.txt" ] && why="$why mds has a fault report;"
    if [ -z "$why" ]; then nm_verdict PASS BRD-S1 "mdfind finds $cnt hits, metadata reads, mds clean"
    else nm_verdict FAIL BRD-S1 "$why"; fi
    if [ "$first" != none ] && [ -n "$first" ]; then nm_verdict PASS B7B-3 "first hit after about ${first}s of waiting"
    else nm_verdict FAIL B7B-3 "no hit within the wait"; fi
}

selftest_pass() { nm_put count 12; nm_put first_hit_seconds 90; nm_put mdls 'kMDItemFSName = "Safari.app"'; nm_put mdslog 'mds: indexed'; : > "$EVID/mdsreports.txt"; echo 0 > "$EVID/mdsreports.rc"; }
selftest_fail() { nm_put count 0; nm_put first_hit_seconds none; nm_put mdls 'kMDItemFSName = (null)'; nm_put mdslog 'mds: Permission for 0 items'; nm_put mdsreports '/Library/Logs/DiagnosticReports/mds-2026.ips'; }
nm_main "$@"
