#!/bin/bash
# nouveau kext link: NMXGPU with the nouveau objects, plus two controls. Scratch-only output; reads the real xkpi tree, never writes it.
# usage: n1-kext.sh <scratch xkpi copy> [out dir]   (run from the census scratch dir, after n1-link-census.sh)
# Output: <out>/NMXNouveau.kext (the candidate), <out>/NMXGood.kext (the xe-era NMXGPU as built today: must link),
#         <out>/NMXBad.kext (a kext with a planted unexported symbol: must be refused). n1-kc-test.sh checks all three on an Intel Mac.
# Same link line as kext/build.sh minus xe_all.o (xe is not part of this kext) plus the nouveau objects; the bundle id stays
# com.nullmoth.NMXGPU because the kext's own kmod glue names it. It is the NMXGPU kext with a third driver, not a second kext.
set -u
XK=${1:?scratch xkpi copy}; AXK=${AVAIL_XK:?set AVAIL_XK to the real xkpi tree}
W=$PWD; case "$W" in */scratch/b8-n0) ;; *) echo "refusing: run from .../scratch/b8-n0 (in $W)"; exit 2;; esac
OUT=${2:-$W/n1-kext-out}; case "$OUT" in "$W"/*) ;; *) echo "refusing: output must be under $W"; exit 2;; esac
OBJ=$W/n1-obj; [ -d "$OBJ" ] && ls "$OBJ"/*.o >/dev/null 2>&1 || { echo "no $OBJ: run n1-link-census.sh first"; exit 2; }
[ "$(ls $W/n1-logs/*.failed 2>/dev/null | wc -l | tr -d ' ')" = 0 ] || { echo "the link census has failed sources; fix those first (RESULT UNKNOWN)"; exit 5; }
# stale objects: a port source or header edited after its object was built means the link would use old code (this once produced duplicate
# RCU symbols from an old nmx_nouveau_port.o). Refuse; re-run n1-link-census.sh.
stale=0
for f in "$XK"/override/nouveau/*.c "$XK"/override/nouveau/*.h "$XK"/fork_nouveau.py; do
  [ -f "$f" ] || continue
  for o in "$OBJ"/*.o; do [ "$f" -nt "$o" ] && { echo "stale: $(basename "$f") is newer than $(basename "$o")"; stale=1; break; }; done
done
[ "$stale" = 0 ] || { echo "objects in $OBJ are older than the port sources: re-run n1-link-census.sh first"; exit 5; }
rm -rf "$OUT" "$W/n1-kext-obj"; mkdir -p "$OUT" "$W/n1-kext-obj"
SDK=$(xcrun --sdk macosx --show-sdk-path); KF=$SDK/System/Library/Frameworks/Kernel.framework/Headers
# 0 the controls first, independent of nouveau, so they exist whatever happens to the candidate
link() {  # <out kext dir> <exec name> <extra objects...>
  k=$1; en=$2; shift 2; mkdir -p "$k/Contents/MacOS"
  xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -fapple-kext -nostdlib -Xlinker -kext "$@" -lkmodc++ -lkmod -lcc_kext -o "$k/Contents/MacOS/$en" 2> "$k.link.log"
}
# controls: the NMXGPU kext as built today (the loader's known-good), and a kext that needs a symbol nothing exports
G=$AXK/out/NMXGPU.kext; [ -f "$G/Contents/MacOS/NMXGPU" ] || { echo "no known-good $G (build kext/build.sh output missing); stopping"; exit 3; }
mkdir -p "$OUT/NMXGood.kext"; cp -R "$G/Contents" "$OUT/NMXGood.kext/"
printf 'extern int nmx_planted_unexported_symbol(void);\nint nmx_bad_use(void){return nmx_planted_unexported_symbol();}\n' > n1-kext-obj/bad.c
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -mkernel -fapple-kext -nostdinc -isysroot "$SDK" -I"$KF" -DKERNEL -c n1-kext-obj/bad.c -o n1-kext-obj/bad.o || exit 3
# the bad kext is the good one's link line with the planted object added, so only that symbol differs
link "$OUT/NMXBad.kext" NMXGPU "$AXK"/obj/*.o "$AXK"/obj-i915/*.o "$AXK"/xe_all.o "$AXK"/lkobj/*.o "$AXK"/srcobj/*.o $(ls "$AXK"/xnuobj/*.o | grep -v '/nmx_npu_kext\.o$') n1-kext-obj/bad.o
[ -f "$OUT/NMXBad.kext/Contents/MacOS/NMXGPU" ] || { echo "the bad control did not link (a kext link allows undefined symbols; it must exist to be refused later)"; tail -3 "$OUT/NMXBad.kext.link.log"; exit 3; }
cp "$OUT/NMXGood.kext/Contents/Info.plist" "$OUT/NMXBad.kext/Contents/Info.plist"

# 1 the IOKit glue with NVIDIA opt-in, compiled with ccxx.sh's flags into the scratch dir
python3 "$XK/fork_nmx_kext_nvidia.py" "$AXK/xnu/nmx_kext.cpp" "$W/n1-kext-obj/nmx_kext.cpp" || exit 4
sed -e "s#^X=.*#X=$AXK#" -e '/^mkdir -p /d' -e '/^cp -p /d' -e "s#-I\$X/bsdcompat/include/nmxxnu#-I\$X/bsdcompat/include/nmxxnu -I$W/n1-kext-obj -I\$X/xnu#" \
    "$AXK/ccxx.sh" > ccxx-n1.sh
NMX_OBJ=$W/n1-kext-obj/nmx_kext.o bash ccxx-n1.sh "$W/n1-kext-obj/nmx_kext.cpp" > n1-kext-obj/cc.log 2>&1 || { grep -m5 error n1-kext-obj/cc.log; echo "glue compile failed"; exit 6; }
# 1b the runtime sources rt.sh would compile that the shared xkpi lkobj lacks (today linux_rcu.c: linux_call_rcu, linux_rcu_barrier, srcu_*;
# and override/src/nmx_fb_bridge.c, which defines nmx_fb_power for nmx_fb.cpp): same selection rule as rt.sh (LinuxKPI's common/src, minus
# its skip list, an override/src file of the same name replacing the original), compiled with cclk.sh's flags into the scratch dir
LKS=${LKPI_SRC:?set LKPI_SRC to freebsd-src/sys/compat/linuxkpi/common/src}
SKIP=" linux_80211 linux_80211_macops linuxkpi_80211_pm linux_netdev linux_usb linux_i2c linux_i2cbb linux_cmdline linux_eventfd "
mkdir -p "$W/n1-kext-obj/lk"
for f in "$LKS"/*.c "$AXK"/override/src/*.c; do
  b=$(basename "$f" .c)
  case "$SKIP" in *" $b "*) continue;; esac
  [ "$f" != "$AXK/override/src/$b.c" ] && [ -f "$AXK/override/src/$b.c" ] && continue
  [ -f "$AXK/lkobj/$b.o" ] && continue
  NMX_OBJ=$W/n1-kext-obj/lk/$b.o bash "$AXK/cclk.sh" "$f" > "$W/n1-kext-obj/lk/$b.log" 2>&1 && echo "lkobj lacks $b.o: compiled from $(basename "$(dirname "$f")")" || { grep -m3 error: "$W/n1-kext-obj/lk/$b.log"; echo "compile of $b failed"; exit 6; }
done
EXTRA_LK=$(ls "$W"/n1-kext-obj/lk/*.o 2>/dev/null)
# 1c the whole link list, checked BEFORE linking (a kext link accepts undefined symbols; only the kernel collection refuses them, so this
# is the offline version of that gate): every object the kext links is a provider and a consumer, plus the kernel exports
KS=${KERNEL_SYMS:-$XK/kernel-syms.txt}; kargs=(); [ -f "$KS" ] && kargs=(--kernel "$KS")
NOUV=$(ls "$OBJ"/*.o | grep -v '/nmx_ctl_')
XNU=$(ls "$AXK"/xnuobj/*.o | grep -v -e '/nmx_npu_kext\.o$' -e '/nmx_kext\.o$')
ls "$AXK"/obj/*.o "$AXK"/obj-i915/*.o $NOUV "$AXK"/lkobj/*.o $EXTRA_LK "$AXK"/srcobj/*.o $XNU "$W/n1-kext-obj/nmx_kext.o" > n1-linklist.txt
echo "kext link list: $(wc -l < n1-linklist.txt | tr -d ' ') objects"
python3 "$XK/n1_linkdiff.py" --full n1-linklist.txt ${kargs[@]+"${kargs[@]}"} | tee n1-kext-obj/full-link.txt | head -70
[ "${PIPESTATUS[0]}" = 0 ] || { echo "the whole-link census found symbols nothing in the link list defines (above); the kernel collection would refuse them. stopping (ALLOW_MISSING=1 links anyway)"; [ "${ALLOW_MISSING:-0}" = 1 ] || exit 8; }
# 2 the link: obj + obj-i915 + nouveau + lkobj + srcobj + the xnu objects with the new glue in place of nmx_kext.o
link "$OUT/NMXNouveau.kext" NMXGPU $(cat n1-linklist.txt)
rc=$?
grep -E "error|Undefined|duplicate" "$OUT/NMXNouveau.kext.link.log" | head -40
[ $rc = 0 ] && [ -f "$OUT/NMXNouveau.kext/Contents/MacOS/NMXGPU" ] || { echo "LINK FAILED (log $OUT/NMXNouveau.kext.link.log)"; exit 7; }
# 3 Info.plist: the NMXGPU one plus an NVIDIA personality (vendor + display class; nouveau itself matches by class and reads the chip id from the hardware)
python3 - "$AXK/kext/Info.plist" "$OUT/NMXNouveau.kext/Contents/Info.plist" <<'PY'
import plistlib, sys
p = plistlib.load(open(sys.argv[1], 'rb'))
base = p['IOKitPersonalities']['NMXGPUAMD']
nv = dict(base); nv['IOPCIPrimaryMatch'] = '0x000010de&0x0000ffff'
p['IOKitPersonalities']['NMXGPUNVIDIA'] = nv
plistlib.dump(p, open(sys.argv[2], 'wb'))
print('personalities:', ', '.join(p['IOKitPersonalities']), '| libraries:', ', '.join(p['OSBundleLibraries']))
PY
for k in NMXNouveau NMXGood NMXBad; do printf '%-14s %s B  sha256 %s\n' $k "$(stat -f %z "$OUT/$k.kext/Contents/MacOS/NMXGPU")" "$(shasum -a 256 "$OUT/$k.kext/Contents/MacOS/NMXGPU" | cut -c1-12)"; done
echo "next: copy $OUT to an Intel Mac and run n1-kc-test.sh <that dir> (needs sudo)"
