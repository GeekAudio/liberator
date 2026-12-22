#!/bin/bash
# nouveau 6.14 header census, syntax-only, FULL missing list: every missing header gets an empty stub in a scratch dir and the
# failing files are recompiled until no new missing header shows up (10 rounds at most). Writes only under the scratch dir;
# reads xkpi but never writes into it (cc-xe.sh's own `mkdir -p $X/obj-xe` is removed in the rewrite).
# usage: n0-census.sh <xkpi dir> <linux-6.14 tree>   (run from <scratch>/b8-n0)
set -u
XK=${1:?xkpi dir}; LX=${2:?linux tree}
# the xe control (cc-xe.sh) needs a FULL linux tree (uapi/drm/xe_drm.h and more); the nouveau tree may be sparse
XE_LINUX=${3:-${XE_LINUX:-}}
[ -f "$XE_LINUX/include/uapi/drm/xe_drm.h" ] || { echo "xe control tree $XE_LINUX has no include/uapi/drm/xe_drm.h (pass it as the 3rd argument or set XE_LINUX)"; exit 2; }
W=$PWD; case "$W" in */scratch/b8-n0) ;; *) echo "refusing: run from .../scratch/b8-n0 (in $W)"; exit 2;; esac
[ -f "$XK/cc.sh" ] && [ -f "$XK/cc-xe.sh" ] || { echo "need $XK/cc.sh and $XK/cc-xe.sh"; exit 2; }
N=$LX/drivers/gpu/drm/nouveau
STUBS=$W/stubs
# FINAL_ONLY=1 reuses the stubs of an earlier run and goes straight to the full error pass
if [ "${FINAL_ONLY:-0}" = 1 ]; then [ -d "$STUBS" ] || { echo "FINAL_ONLY needs $STUBS from an earlier run"; exit 2; }; mkdir -p census.d
else rm -rf "$STUBS" census.d; mkdir -p "$STUBS" census.d; fi
# the real compile lines, with the output step replaced by -fsyntax-only and a stub dir last on the path
sed -e 's#^src=\$1; shift#src=$1; shift; X=$NMX_XKPI#' \
    -e 's#-c "\$src" -o \$X/obj/.*$#-fsyntax-only -isystem $NX_UAPI -I$NX_DIR -I$NX_DIR/include -I$NX_DIR/nvkm -I$NX_DIR/include/nvkm -isystem $NX_STUBS $([ -f "$NX_CONFIG" ] \&\& echo -include "$NX_CONFIG") "$src"#' \
    -e 's#^exec xcrun#exec perl -e "alarm 60; exec @ARGV" xcrun#' "$XK/cc.sh" > cc-syntax.sh
sed -e 's#^src=\$1; shift#src=$1; shift; X=$NMX_XKPI#' \
    -e '/^mkdir -p \$X\/obj-xe/d' \
    -e 's#^V=.*#V=$XE_LINUX#' \
    -e 's#-c "\$src" -o \$X/obj-xe/.*$#-fsyntax-only -isystem $NX_STUBS "$src"#' \
    -e 's#^exec xcrun#exec perl -e "alarm 60; exec @ARGV" xcrun#' "$XK/cc-xe.sh" > ccxe-syntax.sh
for s in cc-syntax.sh ccxe-syntax.sh; do
  grep -q -- '-fsyntax-only' $s && ! grep -q -- ' -o \|mkdir' $s || { echo "rewrite of $s failed (no -fsyntax-only, or -o / mkdir left)"; exit 2; }
done
export XE_LINUX NMX_XKPI=$XK NX_UAPI=$LX/include/uapi NX_DIR=$N NX_STUBS=$STUBS
# With port shims (a scratch copy of xkpi that has override/nouveau/): the Kconfig defines and compat header are included before
# every nouveau source, and the source list is what Kbuild builds for the options in override/nouveau/nouveau.configs, not every .c.
NX_CONFIG=$XK/override/nouveau/nmx_nouveau_config.h
if [ -f "$NX_CONFIG" ]; then export NX_CONFIG; echo "shims: $NX_CONFIG"; else NX_CONFIG=/nonexistent; export NX_CONFIG; fi
list_sources() {
  if [ -f "$XK/nouveausrc.py" ] && [ -f "$NX_CONFIG" ]; then
    python3 "$XK/nouveausrc.py" "$LX" $(cat "$XK/override/nouveau/nouveau.configs" 2>/dev/null) | grep -v -e '/nouveau_ttm.c$' -e '/nouveau_platform.c$' | sort
  else
    find "$N" -name '*.c' ! -name nouveau_ttm.c ! -name nouveau_platform.c | sort
  fi
}
# positive controls: a planted missing header must be counted; a known-good xe source, compiled with xe's own flags, must hit none
printf '#include <linux/nmx_planted_missing.h>\n' > control-missing.c
c1=$(bash cc-syntax.sh control-missing.c 2>&1 | grep -c "fatal error: 'linux/nmx_planted_missing.h' file not found")
xe=$XK/xe-src/xe_tile_sysfs.c; [ -f "$xe" ] || xe=$(find "$XK/xe-src" -maxdepth 1 -name '*.c' | head -1)
bash ccxe-syntax.sh "$xe" > control-xe.log 2>&1; c2=$(grep -c "file not found" control-xe.log)
echo "controls: planted header with cc.sh (nouveau tree $LX); xe file with cc-xe.sh, V=$XE_LINUX"
echo "CONTROL planted-missing counted: $c1 (want 1)   known-good xe file with xe flags, file-not-found: $c2 (want 0) [$(basename "$xe")]"
if [ "$c1" != 1 ] || [ "$c2" != 0 ]; then echo "control failed (see $W/control-xe.log); census would read clean or wrong while blind. stopping."; head -12 control-xe.log; exit 3; fi
if [ "${FINAL_ONLY:-0}" != 1 ]; then
# the census: round 1 compiles every nouveau file; later rounds only the files that still failed on a missing header
list_sources > todo.txt
echo "files: $(wc -l < todo.txt)"
: > missing-all.txt
round=0
while [ $round -lt 10 ] && [ -s todo.txt ]; do
  round=$((round+1)); mkdir -p census.d/r$round; : > next.txt; new=0
  while read -r f; do
    b=$(echo "${f#$LX/}" | tr '/' '_')
    bash cc-syntax.sh "$f" > census.d/r$round/$b.log 2>&1
    h=$(grep -m1 "fatal error: .* file not found" census.d/r$round/$b.log | sed -E "s/.*fatal error: '([^']*)'.*/\1/")
    if [ -n "$h" ]; then
      echo "$f" >> next.txt
      echo "r$round $h <- $(grep -m1 "fatal error: .* file not found" census.d/r$round/$b.log | cut -d: -f1) (from ${f#$LX/})" >> missing-all.txt
      if [ ! -e "$STUBS/$h" ]; then mkdir -p "$STUBS/$(dirname "$h")"; : > "$STUBS/$h"; new=$((new+1)); fi
    else rm -f census.d/r$round/$b.log; fi
  done < todo.txt
  echo "round $round: $(wc -l < next.txt | tr -d ' ') files still missing a header, $new new headers stubbed"
  mv next.txt todo.txt
  [ $new -eq 0 ] && break
done
[ -s todo.txt ] && echo "NOT CONVERGED after $round rounds: $(wc -l < todo.txt | tr -d ' ') files still failing; the list below is a floor"
echo "FULL missing header list (files that hit it as their first missing header in the round it was found):"
awk '{print $2}' missing-all.txt | sort | uniq -c | sort -rn | head -120
echo "per header, the headers that include it most (direct includer):"
awk '{h=$2; inc=$4; c[h" <- "inc]++} END{for(k in c) print c[k], k}' missing-all.txt | sort -rn | head -60
echo "logs with the include chains: $W/census.d/r*/ ; every stub: find $STUBS -type f"
fi
# final pass: every file with every stub in place; what else is wrong besides missing headers
list_sources > todo.txt
rm -rf census.d/final; mkdir -p census.d/final; : > final-errors.txt; clean=0; bad=0; total=0
while read -r f; do
  total=$((total+1)); b=$(echo "${f#$LX/}" | tr '/' '_')
  bash cc-syntax.sh "$f" > census.d/final/$b.log 2>&1
  if grep -q "error:" census.d/final/$b.log; then
    bad=$((bad+1)); grep "error:" census.d/final/$b.log | sed -E "s#^[^ ]*: error: ##" | sort -u | sed "s#\$# [${f#$LX/}]#" >> final-errors.txt
  else clean=$((clean+1)); rm -f census.d/final/$b.log; fi
done < todo.txt
echo "FINAL PASS (all $total files, every stub in place): clean $clean, with errors $bad"
echo "top 30 error messages (files hit, message):"
sed -E 's/ \[[^]]*\]$//' final-errors.txt | sort | uniq -c | sort -rn | head -30 | cut -c1-200
echo "files with the most distinct errors:"
sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort | uniq -c | sort -rn | head -10
bash ccxe-syntax.sh "$xe" > control-xe-final.log 2>&1
echo "xe control with stubs, error lines: $(grep -c 'error:' control-xe-final.log) (want 0) [$(basename "$xe")]"
echo "logs: $W/census.d/final/ ; list: $W/final-errors.txt"
