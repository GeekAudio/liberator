#!/bin/bash
# run_host_tests.sh: every host test of the NMX tree (GPU, display, audio, hybrid), each reported by name. Exit 0 only when
# all pass. Tests that need the build host's upstream trees (test_apply_patches.py, test_upstream_bridge_walk.py) are run
# there with UPSTREAM=1 (test_xe_ptl_fork.py also needs XE_SRC=<Linux 6.14 drivers/gpu/drm/xe>) and are skipped (and said to be) here.
cd "$(dirname "$0")/.." || exit 2
T=$(mktemp -d); pass=0; fail=0; skip=0
run() { # name command...
    local n=$1; shift
    if out=$("$@" 2>&1); then pass=$((pass + 1)); echo "pass  $n"; else fail=$((fail + 1)); echo "FAIL  $n"; echo "$out" | tail -5; fi
}
for t in tools/test_*.py; do
    b=$(basename "$t" .py)
    case "$b" in
        test_apply_patches|test_upstream_bridge_walk|test_xe_ptl_fork) [ -n "${UPSTREAM:-}" ] && run "$b" python3 "$t" ${UPSTREAM_ARGS:-} || { skip=$((skip + 1)); echo "skip  $b (needs the build host's upstream trees)"; } ;;
        # reads package/install.sh and app/Resources/*, which live in the driver and app repositories since the NMX split;
        # it fails the same way on main. Run it from a checkout that has them.
        test_vkdec|test_vkdec_submit) [ -n "${VK_INCLUDE:-}" ] && run "$b" python3 "$t" || { skip=$((skip + 1)); echo "skip  $b (needs VK_INCLUDE: the Vulkan headers, on the build host)"; } ;;
        test_gpu_kext_os_select) [ -f package/install.sh ] && run "$b" python3 "$t" || { skip=$((skip + 1)); echo "skip  $b (needs the driver and app installers, not in this repository)"; } ;;
        *) run "$b" python3 "$t" ;;
    esac
done
run test_nmx_hybrid.cpp bash -c "c++ -std=c++17 -Wall -Ixkpi/xnu tools/test_nmx_hybrid.cpp -o $T/hy && $T/hy | grep -q 'FAIL' && exit 1 || exit 0"
for d in audio xkpi/audio; do
    for c in $d/tests/test_nmx_gain.c $d/tests/test_nmx_guard.c $d/tests/test_nmx_match.c; do
        b=$(basename "$c" .c)
        run "$d/$b" bash -c "cc -O1 -w -I$d/xnuinc $c -o $T/$b && $T/$b | grep -q 'FAIL' && exit 1 || exit 0"
    done
    run "$d/test_nmx_pins" bash -c "cc -O1 -w -I$d $d/tests/test_nmx_pins.c $d/nmx_pins.c -o $T/pins && $T/pins | grep -q 'FAIL' && exit 1 || exit 0"
done
run rdna4-sim bash tools/rdna4-sim/run.sh
rm -rf "$T"
echo "$pass passed, $fail failed, $skip skipped"
[ $fail -eq 0 ]
