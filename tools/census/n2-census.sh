#!/bin/bash
# RIG-R1 / RIG-R2 census: Xe2 (Lunar Lake, Battlemage; GT/display IP 20) and Xe3 (Panther Lake, Wildcat Lake; IP 30) in the xkpi xe port.
# Scratch-only, read-only on xkpi and the xe tree, syntax-only compiles. Parts, each with a positive control that must fire first:
#   A  what the port compiles vs excludes (srcs-xe.all minus srcs-xe.txt) and what replaces each excluded file
#   B  Xe2/Xe3 references inside each EXCLUDED file (platform names, graphics/media/display version >= 20)
#   C  Xe2/Xe3 device tables in the compiled tree: platform descriptors, PCI id macros, firmware names
#   D  -fsyntax-only compile of the port's replacement files (the excluded originals are never built) and of the files that carry the IP 20/30 tables, through cc-xe.sh
# usage: n2-census.sh <xkpi dir> [linux-firmware tree]      (run from <scratch>/b8-n2)
set -u
XK=${1:?xkpi dir}; FW=${2:-}
W=$PWD; case "$W" in */scratch/b8-n2) ;; *) echo "refusing: run from .../scratch/b8-n2 (in $W)"; exit 2;; esac
for f in cc-xe.sh srcs-xe.all srcs-xe.txt; do [ -f "$XK/$f" ] || { echo "need $XK/$f"; exit 2; }; done
XE=$XK/xe-src; [ -d "$XE" ] || { echo "no $XE (run all-xe.sh first)"; exit 2; }
rm -rf out; mkdir -p out
cnt() { [ -e "$2" ] || { echo MISSING-FILE; return; }; grep -Ec -- "$1" "$2" 2>/dev/null || true; }
PAT='LUNARLAKE|BATTLEMAGE|PANTHERLAKE|WILDCATLAKE|XE2|XE3|xe2|xe3|lnl|bmg|ptl|wcl|GRAPHICS_VER[A-Z_]*\(.*\) *(>=|==) *(20|30)|MEDIA_VER.*(>=|==) *(13|30)|DISPLAY_VER.*(>=|==) *(20|30)'

echo "== controls"
printf 'xe_planted_lnl_desc PANTHERLAKE\n' > out/ctl.txt
a=$(cnt 'PANTHERLAKE' out/ctl.txt); b=$(cnt 'NMX_PLANTED_ABSENT' out/ctl.txt); c=$(cnt "$PAT" "$XE/xe_pci.c")
echo "planted present $a (want 1)  planted absent $b (want 0)  real xe_pci.c matches the pattern: $c (want >0)"
{ [ "$a" = 1 ] && [ "$b" = 0 ] && [ "$c" != 0 ] && [ "$c" != MISSING-FILE ]; } || { echo "control failed: the pattern or xe_pci.c is wrong. stopping."; exit 3; }
# the exclusion list must be real: all - txt must be non-empty and every excluded file must exist
sort "$XK/srcs-xe.all" > out/all; sort "$XK/srcs-xe.txt" > out/txt
comm -23 out/all out/txt > out/excluded; comm -13 out/all out/txt > out/replacements
ne=$(wc -l < out/excluded | tr -d ' '); echo "excluded: $ne (want >0)  replacements added: $(wc -l < out/replacements | tr -d ' ')"
[ "$ne" -gt 0 ] || { echo "control failed: nothing excluded, srcs lists unchanged?"; exit 3; }

echo; echo "== A excluded files and the port's replacement for each"
while read -r f; do
  b=$(basename "$f" .c); rep=$(grep -E "/nmx_${b#xe_}\.c$|/nmx_${b}\.c$" out/replacements | head -1)
  [ -e "$f" ] && st=present || st=MISSING
  echo "$b  ($st)  replaced by: ${rep:-NONE (dropped)}"
done < out/excluded

echo; echo "== B Xe2/Xe3 references inside each excluded file (a file with hits and no replacement is a hole for IP 20/30)"
while read -r f; do
  n=$(cnt "$PAT" "$f"); echo "$(basename "$f"): $n"
  [ "$n" != MISSING-FILE ] && [ "$n" != 0 ] && grep -En -- "$PAT" "$f" | head -4 | sed 's/^/    /'
done < out/excluded

echo; echo "== C Xe2/Xe3 tables in the compiled tree"
for pat in 'xe2_desc|xe2_[a-z_]*_desc|lnl_desc|bmg_desc' 'xe3_[a-z_]*desc|ptl_desc|wcl_desc' 'INTEL_LNL_IDS|INTEL_BMG_IDS|INTEL_PTL_IDS|INTEL_WCL_IDS'; do
  echo "-- /$pat/"; grep -rEn -- "$pat" "$XE/xe_pci.c" "$XE/xe_pci_types.h" 2>/dev/null | sed "s#$XE/##" | head -8
done
echo "-- PCI id macros: the header that DEFINES them, and the id count per platform (each id is a 0xXXXX token in the define block)"
HDRS=$(for d in "$XK/xe-src" "$XK/override" "$XK/../kpi/drm-kmod/include" "$XK/compat"; do [ -d "$d" ] && find "$d" -name 'pciids.h' -o -name 'i915_pciids.h' 2>/dev/null; done | sort -u)
echo "   headers: ${HDRS:-NONE FOUND}"
for p in LNL BMG PTL WCL; do
  n=0; where=
  for h in $HDRS; do
    c=$(awk -v d="#define INTEL_${p}_IDS" '$0 ~ "^"d {on=1} on {n+=gsub(/0x[0-9A-Fa-f]{4}/,"&")} on && !/\\$/ {on=0} END {print n+0}' "$h")
    [ "$c" -gt 0 ] && { n=$c; where=$(basename "$h"); }
  done
  echo "   $p: $n ids (${where:-not defined in any header})"
done
# control: the counter must read a planted block as exactly 3
printf '#define INTEL_ZZZ_IDS(MACRO__, ...) \\\n\tMACRO__(0x1111, ## __VA_ARGS__), \\\n\tMACRO__(0x2222, ## __VA_ARGS__), \\\n\tMACRO__(0x3333, ## __VA_ARGS__)\n#define OTHER 0x4444\n' > out/pid.h
cz=$(awk -v d="#define INTEL_ZZZ_IDS" '$0 ~ "^"d {on=1} on {n+=gsub(/0x[0-9A-Fa-f]{4}/,"&")} on && !/\\$/ {on=0} END {print n+0}' out/pid.h)
echo "   control: planted block counts $cz (want 3)"; [ "$cz" = 3 ] || { echo "control failed: id counter wrong. stopping."; exit 3; }
echo "-- firmware names the port's patched xe_uc_fw.c carries"
grep -En -- 'fw_def\((LUNARLAKE|BATTLEMAGE|PANTHERLAKE)' "$XE/xe_uc_fw.c" 2>/dev/null | cut -c1-120

echo; echo "== D syntax-only compile (nothing written but logs)"
sed 's/-c "\$src" -o .*$/-fsyntax-only "$src"/' "$XK/cc-xe.sh" > out/cc-xe-syntax.sh
grep -q -- '-fsyntax-only "\$src"' out/cc-xe-syntax.sh || { echo "could not rewrite cc-xe.sh to syntax-only (its last line changed); stopping."; exit 3; }
printf 'int nmx_ok;\n' > out/ok.c; printf 'int nmx_bad( {\n' > out/bad.c
bash out/cc-xe-syntax.sh out/ok.c >out/ok.log 2>&1; ok=$?
bash out/cc-xe-syntax.sh out/bad.c >out/bad.log 2>&1; bad=$?
echo "control: trivial file rc=$ok (want 0), broken file rc=$bad (want non-zero)"
{ [ "$ok" = 0 ] && [ "$bad" != 0 ]; } || { echo "control failed: the syntax-only wrapper does not tell good from bad. stopping."; exit 3; }
{ cat out/replacements; for f in xe_pci.c xe_wa.c xe_uc_fw.c xe_guc.c xe_gt.c xe_hw_engine.c; do echo "$XE/$f"; done; } | sort -u > out/dlist
while read -r f; do
  [ -e "$f" ] || { echo "SKIP missing $(basename "$f")"; continue; }
  bash out/cc-xe-syntax.sh "$f" > "out/$(basename "$f").log" 2>&1; rc=$?
  echo "$(basename "$f"): rc=$rc errors=$(grep -c 'error:' "out/$(basename "$f").log")  first: $(grep -m1 'error:' "out/$(basename "$f").log")"
done < out/dlist

echo; echo "== firmware"
if [ -n "$FW" ] && [ -d "$FW" ]; then
  echo "control: $(ls "$FW"/i915/skl_dmc_ver1_27.bin 2>/dev/null | wc -l | tr -d ' ') of 1 found (want 1)"
  ls "$FW"/xe/lnl_* "$FW"/xe/bmg_* "$FW"/xe/ptl_* "$FW"/xe/wcl_* 2>&1 | sed "s#$FW/##" | head -20
else echo "skipped (no linux-firmware tree given)"; fi
echo; echo "done; logs in $W/out"
