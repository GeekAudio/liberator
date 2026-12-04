#!/bin/bash
# R11 AMD graphics on a PC (rows B7B-AMDdGPU, B7B-S2 for a discrete card; B7B-AMDiGPU, B7B-S4 for an APU).
# Set NM_KIND=dgpu (an RX 400/500/5000/6000 card) or NM_KIND=apu for the machine in front of you; the two rows of the
# other kind read UNKNOWN. Checks that WindowServer and the Dock are up and that system_profiler lists an AMD adapter with
# Metal support. For an APU run n1-census.sh on it first, as the plan says. Read-only; never restarts the machine and
# never touches boot files, kernel collections or startup kexts. No screen capture.
# Needs: NM_TARGET, NM_EXPECT_OS=27, NM_KIND.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R11; ROWS="B7B-AMDdGPU B7B-S2 B7B-AMDiGPU B7B-S4"
PASS_ROWS="B7B-AMDdGPU B7B-S2"; FAIL_ROWS="B7B-AMDdGPU B7B-S2"

collect() {
    nm_save displays 'system_profiler SPDisplaysDataType'
    nm_save desktop 'pgrep -x WindowServer | head -1; pgrep -x Dock | head -1'
    nm_save cpu 'sysctl -n machdep.cpu.brand_string'
}
evaluate() {
    local r mine why=""
    case "${NM_KIND:-}" in dgpu) mine="B7B-AMDdGPU B7B-S2";; apu) mine="B7B-AMDiGPU B7B-S4";; *) nm_unknown_all "set NM_KIND=dgpu or apu"; return;; esac
    if ! nm_ok displays || ! nm_ok desktop; then nm_unknown_all "the display list or the desktop processes were not read"; return; fi
    [ "$(grep -c . "$EVID/desktop.txt")" -ge 2 ] || why="$why WindowServer or the Dock is not running;"
    nm_has displays '(Vendor|Chipset Model): .*(AMD|ATI|Radeon)' || why="$why no AMD adapter listed;"
    nm_has displays 'Metal.*(Supported|Metal [0-9])' || why="$why no Metal support line;"
    for r in $ROWS; do
        case " $mine " in *" $r "*)
            if [ -z "$why" ]; then nm_verdict PASS "$r" "AMD adapter with Metal, desktop up ($NM_KIND)"; else nm_verdict FAIL "$r" "$why"; fi;;
        *) nm_verdict UNKNOWN "$r" "this run was for NM_KIND=$NM_KIND; run again on the other kind of machine";; esac
    done
}
selftest_pass() { export NM_KIND=dgpu; nm_put displays "$(printf 'Graphics/Displays:\n    AMD Radeon RX 6600:\n      Chipset Model: AMD Radeon RX 6600\n      Vendor: AMD (0x1002)\n      Metal Support: Metal 3')"; nm_put desktop "$(printf '300\n310')"; }
selftest_fail() { export NM_KIND=dgpu; nm_put displays "$(printf 'Graphics/Displays:\n    Display:\n      Resolution: 1024x768')"; nm_put desktop '300'; }
nm_main "$@"
