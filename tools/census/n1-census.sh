#!/bin/bash
# RIG-R3 / RIG-R5 census: what the pinned drm-kmod tree and the existing xkpi builds already hold for Rocket Lake (i915, gen12) and
# for Raphael / Granite Ridge (amdgpu, GC 10.3.6, PCI 164E / 13C0). Scratch-only, read-only on xkpi and the trees, four parts, every
# part has a positive control that must fire before its zero counts as a zero:
#   A  source facts: device-info / PCI-id / firmware-name / IP-version lines, by grep
#   B  built objects: whether the compiled i915 / amdgpu objects already carry them (strings), when obj dirs exist
#   C  firmware files: whether the firmware these chips load is on the box (needs a linux-firmware tree; skipped, loudly, without)
#   D  syntax-only compile (-fsyntax-only, nothing written but logs) of the files that carry the chip tables, through cc-i915.sh / cc.sh
# usage: n1-census.sh <xkpi dir> <drm-kmod tree> [linux-firmware tree]      (run from <scratch>/b8-n1)
set -u
XK=${1:?xkpi dir}; DK=${2:?drm-kmod tree}; FW=${3:-}
W=$PWD; case "$W" in */scratch/b8-n1) ;; *) echo "refusing: run from .../scratch/b8-n1 (in $W)"; exit 2;; esac
[ -f "$XK/cc.sh" ] && [ -f "$XK/cc-i915.sh" ] || { echo "need $XK/cc.sh and $XK/cc-i915.sh"; exit 2; }
I9=$DK/drivers/gpu/drm/i915; AM=$DK/drivers/gpu/drm/amd/amdgpu
[ -d "$I9" ] && [ -d "$AM" ] || { echo "no i915 or amdgpu directory under $DK/drivers/gpu/drm"; exit 2; }
rm -rf out; mkdir -p out
# a count that must come from a real file: grep -c on a missing path would print 0 and read as "absent"
cnt() { [ -e "$2" ] || { echo "MISSING-FILE"; return; }; grep -Ec -- "$1" "$2" 2>/dev/null || true; }
fail=0
echo "== controls (part A)"
printf 'broadwell_info rkl_info nmx_planted_never_present\n' > out/ctl.txt
c_pos=$(cnt 'rkl_info' out/ctl.txt); c_neg=$(cnt 'nmx_planted_NOT_THERE' out/ctl.txt)
c_real=$(cnt 'broadwell_info' "$I9/i915_pci.c")
echo "planted present: $c_pos (want 1)  planted absent: $c_neg (want 0)  known-present in the real i915_pci.c (broadwell_info): $c_real (want >0)"
{ [ "$c_pos" = 1 ] && [ "$c_neg" = 0 ] && [ "$c_real" != 0 ] && [ "$c_real" != MISSING-FILE ]; } || { echo "control failed: the grep reads wrong or i915_pci.c is not where expected. stopping."; exit 3; }

echo; echo "== A1 Rocket Lake in i915 (Linux names: rkl_info, INTEL_ROCKETLAKE_IDS, PLATFORM_ROCKETLAKE, rkl_dmc)"
for pat in 'rkl_info' 'INTEL_ROCKETLAKE_IDS|INTEL_RKL_IDS' 'ROCKETLAKE' 'rkl_dmc' 'DISPLAY_VER.*12|XE_LPD|tgl'; do
  echo "-- /$pat/"; grep -rEn -- "$pat" "$I9" --include='*.c' --include='*.h' 2>/dev/null | sed "s#$I9/##" | head -8
done
echo "-- PCI ids this route names (4C80 4C8A 4C8B 4C8C 4C90 4C9A) found in the tree's id tables:"
grep -rEio -- '0x4C(80|8A|8B|8C|90|9A)|4C(80|8A|8B|8C|90|9A)' "$DK/include/drm/intel/i915_pciids.h" "$DK/include/drm/i915_pciids.h" 2>/dev/null | tr 'a-f' 'A-F' | sort | uniq -c
echo "-- the platform's firmware names in the tree (intel_dmc.c / intel_uc_fw.c):"
grep -rEn -- 'rkl_dmc|i915/rkl' "$I9" 2>/dev/null | sed "s#$I9/##" | head -5

echo; echo "== A2 Raphael / Granite Ridge in amdgpu (IP discovery; GC 10.3.6, PCI 164E / 13C0)"
for pat in 'IP_VERSION\(10, ?3, ?6\)' 'gc_10_3_6' 'sdma_5_2_6|sdma_v5_2' '0x164[Ee]|0x13[Cc]0' 'CHIP_IP_DISCOVERY'; do
  echo "-- /$pat/"; grep -rEn -- "$pat" "$AM" --include='*.c' --include='*.h' 2>/dev/null | sed "s#$AM/##" | head -8
done
echo "-- display (DCN) lines naming 3.1.5 / 3.1.6 (the Raphael display engine is read from IP discovery; confirm against this list):"
grep -rEn -- 'IP_VERSION\(3, ?1, ?[56]\)' "$AM/display" "$AM/amdgpu" --include='*.c' 2>/dev/null | sed "s#$AM/##" | head -8

echo; echo "== B built objects (strings; skipped per tree when its obj dir is not there)"
for pair in "obj-i915:rkl_info|rkl_dmc|i915/rkl" "obj:gc_10_3_6|10_3_6"; do
  d=${pair%%:*}; pat=${pair#*:}
  if [ -d "$XK/$d" ] && [ -n "$(ls "$XK/$d" 2>/dev/null | head -1)" ]; then
    n=$(ls "$XK/$d"/*.o 2>/dev/null | wc -l | tr -d ' ')
    hits=$(for o in "$XK/$d"/*.o; do strings -a "$o" 2>/dev/null | grep -Eq -- "$pat" && basename "$o"; done | head -20)
    echo "-- $d: $n objects; those whose strings match /$pat/: ${hits:-none}"
    # control: the same scan must find a string every object of that kind has
    ctl=$(for o in "$XK/$d"/*.o; do strings -a "$o" 2>/dev/null | grep -q -- 'GCC\|clang\|Apple' && echo y; done | head -1)
    [ "$ctl" = y ] || echo "   (control: no compiler string found in any $d object, so 'none' above proves nothing)"
  else echo "-- $d: no objects under $XK/$d (part B skipped for it; run all-i915.sh / all.sh first)"; fi
done

echo; echo "== C firmware"
if [ -n "$FW" ] && [ -d "$FW" ]; then
  echo "control (a firmware every Intel/AMD tree has): $(ls "$FW"/i915/skl_dmc_ver1_27.bin "$FW"/amdgpu/raven_gpu_info.bin 2>/dev/null | wc -l | tr -d ' ') of 2 found (want >0)"
  echo "Rocket Lake:"; ls -l "$FW"/i915/rkl_dmc_ver* 2>&1 | sed "s#$FW/##" | head -5
  echo "Raphael / GC 10.3.6:"; ls -l "$FW"/amdgpu/gc_10_3_6_* "$FW"/amdgpu/sdma_5_2_6* "$FW"/amdgpu/psp_13_0_5* "$FW"/amdgpu/dcn_3_1_5* "$FW"/amdgpu/vcn_3_1_2* 2>&1 | sed "s#$FW/##" | head -14
else echo "no linux-firmware tree given (3rd argument): part C skipped. Give the mini's linux-firmware checkout to fill it in."; fi

echo; echo "== D syntax-only compile of the table files (nothing written but logs under out/)"
sed -e 's#-c "\$src" -o \$X/obj/.*$#-fsyntax-only "$src"#' -e 's#^exec xcrun#exec perl -e "alarm 120; exec @ARGV" xcrun#' "$XK/cc.sh" > out/cc-syntax.sh
sed -e 's#-c "\$src" -o \$X/obj-i915/.*$#-fsyntax-only "$src"#' -e 's#^exec xcrun#exec perl -e "alarm 120; exec @ARGV" xcrun#' "$XK/cc-i915.sh" > out/cci-syntax.sh
for s in cc-syntax.sh cci-syntax.sh; do grep -q -- '-fsyntax-only' out/$s && ! grep -q -- ' -o \$X/obj' out/$s || { echo "rewrite of $s failed (no -fsyntax-only, or an -o left)"; exit 2; }; done
printf '#include <linux/nmx_planted_missing.h>\n' > out/control-missing.c
d1=$(bash out/cci-syntax.sh out/control-missing.c 2>&1 | grep -c "nmx_planted_missing.h' file not found")
d2=$(bash out/cc-syntax.sh out/control-missing.c 2>&1 | grep -c "nmx_planted_missing.h' file not found")
echo "control planted-missing header counted: i915 flags $d1, amdgpu flags $d2 (want 1 and 1)"
{ [ "$d1" = 1 ] && [ "$d2" = 1 ]; } || { echo "syntax control failed: part D would read clean while blind. stopping."; exit 3; }
k=$I9/i915_pci.c; bash out/cci-syntax.sh "$k" > out/control-good-i915.log 2>&1
echo "known-good i915_pci.c with i915 flags: $(grep -c 'error:' out/control-good-i915.log) errors (want 0)"
for f in "$I9/i915_pci.c" "$I9/intel_device_info.c" "$I9/display/intel_display_device.c" "$I9/display/intel_dmc.c"; do
  [ -f "$f" ] || { echo "i915  $(basename "$f"): not in this tree"; continue; }
  bash out/cci-syntax.sh "$f" > out/i915-$(basename "$f").log 2>&1
  echo "i915  ${f#$DK/}: $(grep -c 'error:' out/i915-$(basename "$f").log) errors; first: $(grep -m1 'error:' out/i915-$(basename "$f").log | cut -c1-160)"
done
for f in "$AM/amdgpu_discovery.c" "$AM/gfx_v10_0.c" "$AM/sdma_v5_2.c" "$AM/gmc_v10_0.c" "$AM/psp_v13_0.c" "$AM/nv.c"; do
  [ -f "$f" ] || { echo "amdgpu ${f#$DK/}: not in this tree"; continue; }
  bash out/cc-syntax.sh "$f" > out/amd-$(basename "$f").log 2>&1
  echo "amdgpu ${f#$DK/}: $(grep -c 'error:' out/amd-$(basename "$f").log) errors; first: $(grep -m1 'error:' out/amd-$(basename "$f").log | cut -c1-160)"
done
echo; echo "reading it: A says whether the code names the chip; B whether the build already carries it; C whether its firmware is on the box; D whether the table files still compile on the shim. A chip with A and D clean but no B is a wiring job, not a port. Logs: $W/out/"
