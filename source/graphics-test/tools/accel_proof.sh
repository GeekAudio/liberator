#!/bin/bash
# Metal on AMD and Intel, offline: the translated shader corpus (SPIR-V from the Metal translator) is compiled into real
# pipelines by Mesa RADV (AMD) and ANV (Intel) on each chip's device info (Mesa drm-shim), after the plugin's own
# capability gate. See docs/ACCELERATION.md.
# usage: ACCEL_CHECK_DIR=... GPU_SRC=... OUT=... tools/accel_proof.sh
D=${ACCEL_CHECK_DIR:?directory with amd_metal_check, list.txt}
G=${GPU_SRC:?directory holding mesa/build-x86}
S=$G/mesa/build-x86/src
OUT=${OUT:?output directory}; mkdir -p $OUT
cd $D
run() { # kind name env...
  local kind=$1 name=$2; shift 2
  ( env "$@" ./amd_metal_check caps > $OUT/caps-$name.txt 2>&1
    env "$@" ./amd_metal_check compile list.txt 0 > $OUT/compile-$name.txt 2>&1
    echo "$kind $name caps=$(grep -c '^CAP' $OUT/caps-$name.txt) mods_ok=$(grep -c ' OK' $OUT/compile-$name.txt) fail=$(grep -c ' FAIL' $OUT/compile-$name.txt) skip=$(grep -c ' SKIP' $OUT/compile-$name.txt)" >> $OUT/summary.txt )
}
: > $OUT/summary.txt
for g in strix1 navi33 gfx1201 renoir polaris12; do
  run AMD $g AMDGPU_GPU_ID=$g DYLD_INSERT_LIBRARIES=$S/amd/drm-shim/libamdgpu_noop_drm_shim.dylib VK_DRIVER_FILES=$S/amd/vulkan/radeon_devenv_icd.x86_64.json
done
for g in skl tgl adl mtl arl lnl bmg; do
  run INTL $g INTEL_STUB_GPU_PLATFORM=$g DYLD_INSERT_LIBRARIES=$S/intel/libintel_noop_drm_shim.dylib VK_DRIVER_FILES=$S/intel/vulkan/intel_devenv_icd.x86_64.json
done
echo finished >> $OUT/summary.txt
