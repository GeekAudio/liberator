#!/bin/bash
# R9 the white screen of report NM-4T74KWR3 (row B7B-14). No machine of ours is involved: it reads what the reporter sent.
# Ask the reporter for (1) a photo of the white screen and (2) the output of
#   log show --predicate 'process == "WindowServer"' --last 5m
# saved as a text file with "windowserver" in its name, and put both in NM_LOGS. The log is searched for a fault, crash
# or assertion; whether the photo shows a desktop is for a person: set NM_PHOTO_READ=ok after looking (or rerun --evaluate).
# Reads files only. Never restarts anything and never touches boot files, kernel collections or startup kexts.
# Needs: NM_LOGS.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R9; ROWS="B7B-14"; NM_MODE=logs

collect() { :; }
evaluate() {
    local photo log hit p l
    [ -n "${NM_LOGS:-}" ] || { nm_verdict UNKNOWN B7B-14 "NM_LOGS is not set"; return; }
    photo=$(ls "$NM_LOGS"/*.jpg "$NM_LOGS"/*.jpeg "$NM_LOGS"/*.png "$NM_LOGS"/*.heic 2>/dev/null | head -n 1)
    log=$(ls "$NM_LOGS"/*[Ww]indow[Ss]erver*.txt 2>/dev/null | head -n 1)
    if [ -z "$photo" ] || [ -z "$log" ]; then
        [ -n "$photo" ] && p=received || p=missing; [ -n "$log" ] && l=received || l=missing
        nm_verdict UNKNOWN B7B-14 "waiting on the reporter: photo $p, WindowServer log $l"; return
    fi
    [ -s "$log" ] || { nm_verdict UNKNOWN B7B-14 "the WindowServer log is empty, which shows nothing"; return; }
    hit=$(grep -Ei 'fault|crash|assert|segmentation|panic' "$log" | head -n 1 | cut -c1-160)
    if [ -n "$hit" ]; then nm_verdict FAIL B7B-14 "WindowServer log: $hit"
    elif [ "${NM_PHOTO_READ:-}" = ok ]; then nm_verdict PASS B7B-14 "no WindowServer fault and the photo shows a desktop"
    else nm_verdict UNKNOWN B7B-14 "no WindowServer fault in $(wc -l < "$log" | tr -d ' ') lines; a person reads the photo (set NM_PHOTO_READ=ok)"; fi
}
selftest_pass() { export NM_LOGS=$EVID/in; mkdir -p "$NM_LOGS"; : > "$NM_LOGS/white.jpg"; echo 'WindowServer: composited frame' > "$NM_LOGS/windowserver-log.txt"; export NM_PHOTO_READ=ok; }
selftest_fail() { export NM_LOGS=$EVID/in; mkdir -p "$NM_LOGS"; : > "$NM_LOGS/white.jpg"; echo 'WindowServer: fault in display pipe' > "$NM_LOGS/windowserver-log.txt"; }
nm_main "$@"
