#!/bin/bash
# nouveau link census: compile the nouveau sources for real (x86_64 kext flags, objects into the scratch dir only) and list the
# symbols they need that the kext's other objects do not provide. Writes only under the scratch dir; reads xkpi, never writes it.
# usage: n1-link-census.sh <scratch xkpi copy> <scratch linux-6.14 tree> [XE_LINUX]   (run from the census scratch dir)
# Needs the shims in <xkpi>/override/nouveau/ (n0 overlay) and applies fork_nouveau_members.py and fork_nouveau.py to the SCRATCH copies.
# Optional: KERNEL_SYMS=<file of kernel export names, nm spelling>, else <xkpi>/kernel-syms.txt if present; without one, kernel
# symbols show up as missing and have to be read as such.
set -u
XK=${1:?scratch xkpi copy}; LX=${2:?scratch linux tree}
W=$PWD; case "$W" in */scratch/b8-n0) ;; *) echo "refusing: run from .../scratch/b8-n0 (in $W)"; exit 2;; esac
case "$XK$LX" in *build/gpu-src*) echo "refusing: point at the scratch copies, not build/gpu-src"; exit 2;; esac
[ -f "$XK/cc.sh" ] && [ -f "$XK/override/nouveau/nmx_nouveau_config.h" ] || { echo "need $XK/cc.sh and the n0 overlay"; exit 2; }
N=$LX/drivers/gpu/drm/nouveau; OBJ=$W/n1-obj; LOGS=$W/n1-logs; STUBS=$W/stubs
python3 "$XK/fork_nouveau_members.py" "$XK" || exit 4
python3 "$XK/fork_nouveau.py" "$LX" || exit 4
rm -rf "$OBJ" "$LOGS"; mkdir -p "$OBJ" "$LOGS"
# the real compile line, output step pointed at $NX_OBJ
sed -e 's#^src=\$1; shift#src=$1; shift; X=$NMX_XKPI#' \
    -e 's#-c "\$src" -o \$X/obj/.*$#-isystem $NX_UAPI -I$NX_DIR -I$NX_DIR/include -I$NX_DIR/nvkm -I$NX_DIR/include/nvkm -isystem $NX_STUBS -include "$NX_CONFIG" -c "$src" -o "$NX_OBJ"#' \
    -e 's#\$(sed "s/^/ /" \$X/amd.flags | tr "\\n" " ")#$(grep -v "KBUILD_MODNAME\\|PARAM_PREFIX" $X/amd.flags | sed "s/^/ /" | tr "\\n" " ") -DKBUILD_MODNAME=\\"nouveau\\" -DLINUXKPI_PARAM_PREFIX=nouveau_ -DDRM_SYSCTL_PARAM_PREFIX=_nouveau#' \
    -e 's#^exec xcrun#exec perl -e "alarm 120; exec @ARGV" xcrun#' "$XK/cc.sh" > cc-link.sh
grep -q -- '-o "\$NX_OBJ"' cc-link.sh || { echo "rewrite of cc.sh failed"; exit 2; }
grep -q 'LINUXKPI_PARAM_PREFIX=nouveau_' cc-link.sh && ! grep -q 'LINUXKPI_PARAM_PREFIX=amdgpu_' cc-link.sh || { echo "rewrite of cc.sh failed"; exit 2; }
export NMX_XKPI=$XK NX_UAPI=$LX/include/uapi NX_DIR=$N NX_STUBS=$STUBS NX_CONFIG=$XK/override/nouveau/nmx_nouveau_config.h
{ python3 "$XK/nouveausrc.py" "$LX" $(cat "$XK/override/nouveau/nouveau.configs" 2>/dev/null) | grep -v -e '/nouveau_platform.c$'
  ls "$XK"/override/nouveau/*.c; } | sort > n1-srcs.txt
echo "sources: $(wc -l < n1-srcs.txt)"
# the xe rule: no GPL-SPDX file in the build. ALLOW_GPL=<basename,...> lets named files through for one run, loudly.
for h in drm/drm.h drm/drm_mode.h drm/drm_fourcc.h drm/nouveau_drm.h; do [ -f "$LX/include/uapi/$h" ] && echo "$LX/include/uapi/$h"; done > n1-gpl-list.txt; cat n1-srcs.txt >> n1-gpl-list.txt
python3 "$XK/n1_gplcheck.py" "$N" n1-gpl-list.txt ${ALLOW_GPL:+--allow "$ALLOW_GPL"} || exit 7
one() { f=$1; b=$(echo "${f#/}" | tr '/' '_'); NX_OBJ=$OBJ/$b.o bash cc-link.sh "$f" > "$LOGS/$b.log" 2>&1 || touch "$LOGS/$b.failed"; }
export -f one; export OBJ LOGS
# control for the check above: a planted source with #error goes through the same compile function and must be recorded as failed
printf '#error planted compile failure\n' > ctl-bad.c
one "$W/ctl-bad.c"
badb=$(echo "${W#/}/ctl-bad.c" | tr '/' '_')
if [ -f "$LOGS/$badb.failed" ] && [ ! -f "$OBJ/$badb.o" ]; then echo "CONTROL planted compile failure detected: yes"; rm -f "$LOGS/$badb".*; else echo "CONTROL planted compile failure detected: NO (the failure check is blind); stopping"; exit 3; fi
xargs -P 6 -I{} bash -c 'one "$@"' _ {} < n1-srcs.txt
nsrc=$(wc -l < n1-srcs.txt | tr -d ' ')
nfail=$(ls "$LOGS"/*.failed 2>/dev/null | wc -l | tr -d ' ')
nobj=$(ls "$OBJ"/*.o 2>/dev/null | wc -l | tr -d ' ')
echo "sources: $nsrc   compiled: $nobj   failed: $nfail (logs: $LOGS)"
for f in "$LOGS"/*.failed; do [ -f "$f" ] && { echo "--- ${f%.failed}"; grep -m3 'error' "${f%.failed}.log"; }; done 2>/dev/null | head -40
# a link census over a partial object set reads as clean (the missing files' needs are simply absent): any failure makes it UNKNOWN
if [ "$nfail" != 0 ] || [ "$nobj" != "$nsrc" ]; then
  echo "RESULT UNKNOWN: $nfail source(s) failed to compile and $nobj of $nsrc objects exist; the missing-symbol list would cover only the objects that compiled. Failed: $(for f in "$LOGS"/*.failed; do [ -f "$f" ] && basename "${f%.failed}" | sed "s#^.*drivers_gpu_drm_nouveau_##; s#^.*override_nouveau_##" ; done | tr "\n" " ")"
  [ "${ALLOW_PARTIAL:-0}" = 1 ] || { echo "stopping (ALLOW_PARTIAL=1 prints the partial list anyway, marked UNKNOWN)"; exit 5; }
fi
# what the kext links besides nouveau: the SAME object list kext/build.sh links for the xe kext (obj obj-i915 lkobj srcobj xnuobj, minus
# nmx_npu_kext.o; obj-xe is folded into one object that exports nothing). The scratch xkpi copy leaves these directories out, so they are
# read from the real xkpi tree (read only): AVAIL_XK (required). A missing or empty directory STOPS:
# an empty provided set reads as "everything is missing".
AXK=${AVAIL_XK:?set AVAIL_XK to the real xkpi tree}
: > avail.txt
for d in obj obj-i915 lkobj srcobj xnuobj; do
  n=$(ls "$AXK/$d"/*.o 2>/dev/null | grep -v '/nmx_npu_kext\.o$' | wc -l | tr -d ' ')
  echo "  provided from $AXK/$d: $n objects"
  [ "$n" -gt 0 ] || { echo "no objects in $AXK/$d; stopping"; exit 3; }
  for o in $(ls "$AXK/$d"/*.o | grep -v '/nmx_npu_kext\.o$'); do nm -arch x86_64 -gU "$o" 2>/dev/null | awk 'NF>=3{print $NF}'; done >> avail.txt
done
sort -u avail.txt -o avail.txt
echo "provided by xkpi objects: $(wc -l < avail.txt | tr -d ' ') symbols"
KS=${KERNEL_SYMS:-$XK/kernel-syms.txt}; kargs=(); [ -f "$KS" ] && kargs=(--kernel "$KS") && echo "kernel export list: $KS"
# controls: one object needs a symbol nobody provides, one needs a symbol xkpi provides
known=$(grep -m1 -E "^_[A-Za-z_][A-Za-z0-9_]*\$" avail.txt); [ -n "$known" ] || { echo "no xkpi symbols found (obj/*.o missing?); stopping"; exit 3; }
mkdir -p ctl
printf 'extern int nmx_planted_undefined_symbol(void);\nint nmx_ctl_a(void){return nmx_planted_undefined_symbol();}\n' > ctl/a.c
printf 'extern char %s[];\nchar *nmx_ctl_b(void){return %s;}\n' "${known#_}" "${known#_}" > ctl/b.c
for c in a b; do xcrun clang -arch x86_64 -c ctl/$c.c -o "$OBJ/nmx_ctl_$c.o" || { echo "control $c did not compile"; exit 3; }; done
# symbols the nouveau objects DEFINE that another xkpi object already defines: the kext link would stop on each (module-parameter names
# carry the LINUXKPI_PARAM_PREFIX, the usual cause). Printed here so a clash shows before the kext link.
for o in $(ls "$OBJ"/*.o | grep -v '/nmx_ctl_'); do nm -arch x86_64 -gU "$o" 2>/dev/null | awk 'NF>=3 && $2 ~ /^[TDSBRC]$/ {print $NF}'; done | sort -u > own-defined.txt
comm -12 own-defined.txt avail.txt > clash.txt
echo "symbols defined by both nouveau and xkpi objects: $(wc -l < clash.txt | tr -d ' ')"; head -20 clash.txt
python3 "$XK/n1_linkdiff.py" "$OBJ" avail.txt "${kargs[@]}" --out "$W/n1-out"
