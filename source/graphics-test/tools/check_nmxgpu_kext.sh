#!/bin/bash
# check_nmxgpu_kext.sh <NMXGPU.kext> <kernel export list> [old NMXGPU.kext]: the offline gate for the release NMXGPU kext.
#   1  every undefined symbol is in the kernel export list (the list is a file of nm-style names, one per line): 0 missing
#      (a kext link accepts undefined symbols; only the kernel collection refuses them, so this is the offline version of that gate)
#   2  the kext has _kmod_info, and its bundle id is com.nullmoth.NMXGPU (the kmod glue in xnu/nmx_kext.cpp names it)
#   3  all four drivers are present: AMD, i915, xe and nouveau probe symbols
#   4  with an old kext: it has every GLOBAL symbol the old one defined (nothing was dropped; local names carry compiler numbering)
#   5  controls: a planted unknown symbol must be reported missing, and a symbol that is in the list must not be
# Exit 0 only when everything holds. A check that cannot run stops (exit 2); it never reads as clean.
set -u
K=${1:?NMXGPU.kext}; HAVE=${2:?kernel export list}; OLD=${3:-}
B=$K/Contents/MacOS/NMXGPU
[ -f "$B" ] && [ -s "$HAVE" ] || { echo "STOP: need $B and a non-empty $HAVE"; exit 2; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rc=0
nm -arch x86_64 -u "$B" 2>/dev/null | awk '{print $NF}' | sort -u > "$T/undef"
[ -s "$T/undef" ] || { echo "STOP: nm -u of the kext printed nothing (UNKNOWN, not clean)"; exit 2; }
sort -u "$HAVE" > "$T/have"
miss=$(comm -23 "$T/undef" "$T/have" | wc -l | tr -d ' ')
echo "undefined symbols: $(wc -l < "$T/undef" | tr -d ' ')   missing from the export list: $miss"
[ "$miss" = 0 ] || { comm -23 "$T/undef" "$T/have" | head -20; rc=1; }
# controls for the comparison above
{ cat "$T/undef"; echo _nmx_planted_unknown_symbol; } | sort -u > "$T/undef2"
[ "$(comm -23 "$T/undef2" "$T/have" | wc -l | tr -d ' ')" = 1 ] && echo "control: planted unknown symbol reported missing: yes" || { echo "control: planted unknown symbol reported missing: NO (the check is blind)"; exit 2; }
k=$(head -1 "$T/undef"); grep -qxF "$k" "$T/have" && echo "control: a listed symbol ($k) is not reported: yes" || { echo "control: $k is undefined but not listed, yet the count above is 0?"; [ "$miss" = 0 ] && exit 2; }
nm -arch x86_64 "$B" > "$T/all"
for s in _kmod_info _amdgpu_pci_probe _i915_pci_probe _xe_pci_probe _nmx_xe_set_render_only _nouveau_drm_probe; do
  grep -qE " $s\$" "$T/all" && echo "present: $s" || { echo "MISSING: $s"; rc=1; }
done
echo "nouveau/nvkm symbols: $(grep -ciE 'nouveau|nvkm' "$T/all")   xe symbols: $(grep -c '_xe_' "$T/all")"
id=$(/usr/libexec/PlistBuddy -c "Print :CFBundleIdentifier" "$K/Contents/Info.plist" 2>/dev/null)
[ "$id" = com.nullmoth.NMXGPU ] && echo "bundle id: $id" || { echo "bundle id is '$id', want com.nullmoth.NMXGPU"; rc=1; }
n=$(python3 -c "import plistlib,sys; p=plistlib.load(open(sys.argv[1],'rb'))['IOKitPersonalities']; print(len(p['NMXGPUNVIDIA']['IOPCIPrimaryMatch'].split()) if 'NMXGPUNVIDIA' in p else -1)" "$K/Contents/Info.plist")
[ "$n" = 21 ] && echo "NVIDIA personality matches $n ids (the GV100 set)" || { echo "NVIDIA personality: $n match ids, want 21"; rc=1; }
strings -a "$B" | grep -qx nmxnvidia && echo "opt-in boot argument nmxnvidia present" || { echo "boot argument nmxnvidia not in the kext"; rc=1; }
if [ -n "$OLD" ]; then
  nm -arch x86_64 "$OLD/Contents/MacOS/NMXGPU" 2>/dev/null | awk 'NF>=3 && $2 ~ /^[A-TV-Z]$/ {print $3}' | sort -u > "$T/old"
  awk 'NF>=3 && $2 ~ /^[A-TV-Z]$/ {print $3}' "$T/all" | sort -u > "$T/new"
  [ -s "$T/old" ] || { echo "STOP: the old kext printed no symbols"; exit 2; }
  lost=$(comm -23 "$T/old" "$T/new" | wc -l | tr -d ' ')
  echo "global symbols the old kext defined: $(wc -l < "$T/old" | tr -d ' ')   not in the new one: $lost"
  [ "$lost" = 0 ] || { comm -23 "$T/old" "$T/new" | head -10; rc=1; }
fi
[ $rc = 0 ] && echo "GATE PASS" || echo "GATE FAIL"
exit $rc
