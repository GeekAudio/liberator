#!/bin/bash
# vk_xe_matrix.sh: ANV's xe backend on every Meteor Lake, Arrow Lake and Lunar Lake id the port routes, through the xe
# drm-shim (intel_xe_noop_drm_shim.c). One line per id: device name + vkCreateDevice and a compute pipeline, or the
# first error. Two controls: the i915 shim on MTL (the old path, must still pass) and the xe shim with its GT topology
# query made to fail (must FAIL, which proves ANV really asked the xe shim).
cd "${NMX_GPU_SRC:?set NMX_GPU_SRC to the folder holding mesa/build-x86 and vkprobe}" || exit 1
S=$PWD/mesa/build-x86/src
XE=$S/intel/libintel_xe_noop_drm_shim.dylib
I915=$S/intel/libintel_noop_drm_shim.dylib
ICD=$S/intel/vulkan/intel_devenv_icd.x86_64.json
pass=0; fail=0
run() { # label expect(OK|FAIL) env...
  local label=$1 expect=$2; shift 2
  env "$@" INTEL_XE_IGNORE_EXPERIMENTAL_WARNING=1 VK_DRIVER_FILES=$ICD ./vkprobe >o-xe.txt 2>&1; local rc=$?
  local line got; line=$(grep -m1 "^device" o-xe.txt | sed -E "s/^device 0: //; s/ \| API.*//")
  if grep -q "vkCreateDevice: OK" o-xe.txt && grep -q "compute pipeline: OK" o-xe.txt; then got=OK; else got=FAIL; fi
  if [ "$got" = "$expect" ]; then pass=$((pass+1)); else fail=$((fail+1)); fi
  printf "%-22s want %-4s got %-4s %s\n" "$label" "$expect" "$got" \
    "$( [ $got = OK ] && echo "$line" || echo "rc=$rc $(grep -m1 -iE "error|fail|assert" o-xe.txt | cut -c1-100)")"
}
for id in 7D40 7D45 7D55 7D60 7DD5 7D41 7D51 7D67 7DD1 B640 6420 64A0 64B0; do
  run "xe 8086:$id" OK INTEL_STUB_GPU_DEVICE_ID=$id DYLD_INSERT_LIBRARIES=$XE
done
run "control i915 mtl" OK INTEL_STUB_GPU_PLATFORM=mtl DYLD_INSERT_LIBRARIES=$I915
run "negative xe topo fail" FAIL INTEL_STUB_GPU_DEVICE_ID=7D55 INTEL_XE_SHIM_FAIL_QUERY=5 DYLD_INSERT_LIBRARIES=$XE
echo "xe matrix: $pass as expected, $fail not"
