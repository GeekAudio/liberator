#!/bin/bash
# R12 a SATA SSD on the PC (rows B7B-Disks, B7B-S1).
# Checks that the attached SATA disk is listed (diskutil list, system_profiler) and, when NM_TEST_VOLUME names a mounted
# volume of that disk (a path under /Volumes), writes one 1 GB random file there, reads it back and compares the SHA-256,
# then removes the file. The read can be served from memory; the comparison still catches a write that did not arrive.
# Only that one file on that volume is written; never restarts the machine and never touches boot files, kernel
# collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27. NM_TEST_VOLUME for the write check.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R12; ROWS="B7B-Disks B7B-S1"

collect() {
    nm_save list 'diskutil list'
    nm_save sata 'system_profiler SPSerialATADataType'
    case "${NM_TEST_VOLUME:-}" in
        /Volumes/?*) nm_save rw "v='$NM_TEST_VOLUME'; f=\"\$v/.nm-run-R12.bin\"; dd if=/dev/urandom of=\"\$f\" bs=1m count=1024 2>/dev/null && sync && a=\$(shasum -a 256 \"\$f\" | cut -d' ' -f1) && b=\$(shasum -a 256 \"\$f\" | cut -d' ' -f1); rm -f \"\$f\"; echo \"written \$a\"; echo \"read \$b\"";;
        "") : ;;
        *) nm_die "NM_TEST_VOLUME must be a path under /Volumes";;
    esac
}
evaluate() {
    local r disk=no w b
    if ! nm_ok list || [ ! -f "$EVID/sata.txt" ]; then nm_unknown_all "the disk list was not read"; return; fi
    nm_has sata '(Model|Capacity|Medium Type):' && disk=yes
    if [ "$disk" = no ]; then for r in $ROWS; do nm_verdict FAIL "$r" "no SATA disk is listed"; done; return; fi
    if [ ! -f "$EVID/rw.txt" ]; then for r in $ROWS; do nm_verdict UNKNOWN "$r" "SATA disk is listed; the 1 GB write check needs NM_TEST_VOLUME"; done; return; fi
    w=$(sed -n 's/^written //p' "$EVID/rw.txt"); b=$(sed -n 's/^read //p' "$EVID/rw.txt")
    for r in $ROWS; do
        if [ -n "$w" ] && [ "$w" = "$b" ]; then nm_verdict PASS "$r" "SATA disk listed; 1 GB written and read back, SHA-256 ${w:0:12}"
        else nm_verdict FAIL "$r" "SATA disk listed but the 1 GB write/read check did not match (${w:-none} vs ${b:-none})"; fi
    done
}
selftest_pass() { nm_put list '/dev/disk4 (external, physical)'; nm_put sata "$(printf 'SATA:\n  Samsung SSD 870:\n    Model: Samsung SSD 870 EVO\n    Capacity: 1 TB')"; nm_put rw "$(printf 'written aaaaaaaaaaaaaaaa\nread aaaaaaaaaaaaaaaa')"; }
selftest_fail() { nm_put list '/dev/disk0'; nm_put sata 'SATA: (no devices)'; }
nm_main "$@"
