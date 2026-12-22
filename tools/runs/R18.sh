#!/bin/bash
# R18 the "go(2) failed" display bring-up error 0xe00002c7 in the reporters' logs (rows GHL-31, GHL-24, GHL-40).
# No machine of ours is involved. Ask each reporter for the nvload logs of a boot where the screen stayed on the boot
# console, and put each reporter's files in NM_LOGS/<row id>/ (for example NM_LOGS/GHL-31/). A row with no files reads
# UNKNOWN. A row whose files hold the code reads FAIL (it still happens, with the first line kept). A row whose files do
# not hold it reads PASS only with the byte count it looked at, because an empty folder proves nothing.
# Reads files only. Never restarts anything and never touches boot files, kernel collections or startup kexts.
# Needs: NM_LOGS.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R18; ROWS="GHL-31 GHL-24 GHL-40"; NM_MODE=logs

collect() { :; }
evaluate() {
    local r d bytes hit
    for r in $ROWS; do
        d="${NM_LOGS:-/nonexistent}/$r"
        bytes=$(cat "$d"/* 2>/dev/null | wc -c | tr -d ' ')
        if [ "${bytes:-0}" -eq 0 ]; then nm_verdict UNKNOWN "$r" "no log files from this reporter in $r/"; continue; fi
        hit=$(grep -rhi '0xe00002c7' "$d" 2>/dev/null | head -n 1 | cut -c1-160)
        if [ -n "$hit" ]; then nm_verdict FAIL "$r" "still shows the error: $hit"
        else nm_verdict PASS "$r" "no 0xe00002c7 in $bytes bytes of the reporter's logs"; fi
    done
}
selftest_pass() { export NM_LOGS=$EVID/in; local r; for r in $ROWS; do mkdir -p "$NM_LOGS/$r"; echo 'nvload: go(2) ok, head 0 running' > "$NM_LOGS/$r/nvload.txt"; done; }
selftest_fail() { export NM_LOGS=$EVID/in; local r; for r in $ROWS; do mkdir -p "$NM_LOGS/$r"; echo 'nvload: go(2) failed 0xE00002C7' > "$NM_LOGS/$r/nvload.txt"; done; }
nm_main "$@"
