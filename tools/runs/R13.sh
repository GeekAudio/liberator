#!/bin/bash
# R13 a Ryzen PC, and audio on Ryzen and Raptor Lake boards (rows B7B-CPUs, B7B-S5, B7B-S6).
# Reads the newest reached-desktop.txt report (NM_REPORT names one) for its "audio hardware:" and
# "audio driver (NMXAudio):" lines, and the CPU name. B7B-S6 passes when the audio driver line says attached; B7B-CPUs and
# B7B-S5 pass on a Ryzen machine whose report has both lines. On any other CPU those two read UNKNOWN. Read-only; never
# restarts the machine and never touches boot files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R13; ROWS="B7B-CPUs B7B-S5 B7B-S6"

collect() { nm_save_report; nm_save cpu 'sysctl -n machdep.cpu.brand_string'; nm_save desktop 'pgrep -x WindowServer | head -1'; }
evaluate() {
    local hw drv amd=no
    if ! nm_ok report || ! nm_ok cpu; then nm_unknown_all "no report or CPU name was read"; return; fi
    hw=$(grep '^audio hardware:' "$EVID/report.txt" | head -n 1); drv=$(grep '^audio driver (NMXAudio):' "$EVID/report.txt" | head -n 1)
    nm_has cpu 'AMD|Ryzen' && amd=yes
    if [ -z "$hw" ] || [ -z "$drv" ]; then nm_unknown_all "the report lacks the audio lines (an older build wrote it)"; return; fi
    case $drv in
        *"not attached"*) nm_verdict FAIL B7B-S6 "$drv";;
        *attached*)       nm_verdict PASS B7B-S6 "$drv";;
        *)                nm_verdict UNKNOWN B7B-S6 "$drv";;
    esac
    local r
    for r in B7B-CPUs B7B-S5; do
        if [ "$amd" != yes ]; then nm_verdict UNKNOWN "$r" "this CPU is not a Ryzen: $(nm_val cpu)"
        elif nm_ok desktop; then nm_verdict PASS "$r" "Ryzen machine reached the desktop with the audio lines in its report"
        else nm_verdict FAIL "$r" "no WindowServer: the desktop is not up"; fi
    done
}
selftest_pass() { nm_put report "$(printf 'audio hardware: HDA 8086:7A50\naudio driver (NMXAudio): attached, running, 2 engine(s)')"; nm_put cpu 'AMD Ryzen 7 5800X'; nm_put desktop 300; }
selftest_fail() { nm_put report "$(printf 'audio hardware: HDA 8086:7A50\naudio driver (NMXAudio): not attached to any controller')"; nm_put cpu 'AMD Ryzen 7 5800X'; : > "$EVID/desktop.txt"; echo 0 > "$EVID/desktop.rc"; }
nm_main "$@"
