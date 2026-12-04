#!/bin/bash
# R19 an external disk that does not boot or mount (rows GHL-22, GHL-29).
# No machine of ours is involved. Ask each reporter for a photo of the verbose boot (boot-arg -v) and the kernel log of a
# boot with the disk attached, and put each reporter's files in NM_LOGS/<row id>/. Any text file there is searched for
# NM_PATTERN (default: nx_get_volume_group, a storage timeout or error line, or a panic). A row with no files or no photo reads
# UNKNOWN; a hit reads FAIL with its first line; no hit reads PASS only after a person has read the photo
# (NM_PHOTO_READ=ok), else UNKNOWN.
# Reads files only. Never restarts anything and never touches boot files, kernel collections or startup kexts.
# Needs: NM_LOGS.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R19; ROWS="GHL-22 GHL-29"; NM_MODE=logs

collect() { :; }
evaluate() {
    local r d photo text hit p pat=${NM_PATTERN:-'nx_get_volume_group|(IOAHCI|IONVMe|AppleUSB).*(timeout|timed out|error)|panic'}
    for r in $ROWS; do
        d="${NM_LOGS:-/nonexistent}/$r"
        photo=$(ls "$d"/*.jpg "$d"/*.jpeg "$d"/*.png "$d"/*.heic 2>/dev/null | head -n 1)
        text=$(ls "$d"/*.txt "$d"/*.log 2>/dev/null | head -n 1)
        if [ -z "$text" ]; then nm_verdict UNKNOWN "$r" "no kernel log from this reporter in $r/"; continue; fi
        hit=$(grep -hEi "$pat" "$d"/*.txt "$d"/*.log 2>/dev/null | head -n 1 | cut -c1-160)
        if [ -n "$hit" ]; then nm_verdict FAIL "$r" "kernel log: $hit"
        elif [ -n "$photo" ] && [ "${NM_PHOTO_READ:-}" = ok ]; then nm_verdict PASS "$r" "no match for the pattern and the verbose-boot photo was read"
        else [ -n "$photo" ] && p=received || p=missing
            nm_verdict UNKNOWN "$r" "no match for the pattern; photo $p; a person reads it (NM_PHOTO_READ=ok)"; fi
    done
}
selftest_pass() { export NM_LOGS=$EVID/in NM_PHOTO_READ=ok; local r; for r in $ROWS; do mkdir -p "$NM_LOGS/$r"; : > "$NM_LOGS/$r/boot.jpg"; echo 'kernel: disk3 mounted' > "$NM_LOGS/$r/kernel.txt"; done; }
selftest_fail() { export NM_LOGS=$EVID/in; local r; for r in $ROWS; do mkdir -p "$NM_LOGS/$r"; echo 'kernel: nx_get_volume_group error 2' > "$NM_LOGS/$r/kernel.txt"; done; }
nm_main "$@"
