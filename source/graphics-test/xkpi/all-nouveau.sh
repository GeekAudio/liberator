#!/bin/bash
# all-nouveau.sh: compiles Linux 6.14's nouveau (the Kbuild source list for the options in override/nouveau/nouveau.configs, plus the
# port glue in override/nouveau/*.c) into obj-nouveau/. kext/build.sh folds the objects into one object that exports nothing, as it
# does for xe, and links it into NMXGPU; the glue only claims a device when the owner opts in (nmxnvidia boot argument).
# The nouveau tree is COPIED into $X/nouveau-src first (fork_nouveau.py edits it); the shared Linux tree is only read.
# Needs tree-setup.sh to have run (it also applies fork_nouveau_members.py to the build copy, before anything is compiled).
X=${NMX_XKPI:?set NMX_XKPI to the build copy of xkpi/}
# a full Linux 6.14 tree (nouveau and include/uapi): by default the "-full" sibling of the sparse tree cc-xe.sh names
V=${NMX_LINUX:-$(sed -n 's/^V=//p' "$(dirname "$0")/cc-xe.sh" | head -1)-full}
cd "$X" || exit 1
echo "nouveau: Linux tree $V (version $(sed -n "s/^VERSION = //p;s/^PATCHLEVEL = //p" "$V/Makefile" 2>/dev/null | tr "\n" "."))"
case "$X" in */build/gpu-src/*) echo "STOP: $X is under build/gpu-src; set NMX_XKPI to your own copy"; exit 2;; esac
[ -d "$V/drivers/gpu/drm/nouveau" ] && [ -d "$V/include/uapi/drm" ] || { echo "STOP: no nouveau or uapi tree under $V (set NMX_LINUX)"; exit 2; }
grep -q 'nmx: nouveau_drm.c' override/include/linux/pci.h || { echo "STOP: tree-setup.sh has not applied fork_nouveau_members.py to this copy"; exit 2; }
LX=$X/nouveau-src
rm -rf "$LX"; mkdir -p "$LX/drivers/gpu/drm" "$LX/include"
rsync -a "$V/drivers/gpu/drm/nouveau" "$LX/drivers/gpu/drm/" || exit 1
rsync -a "$V/include/uapi" "$LX/include/" || exit 1
/opt/homebrew/bin/python3 fork_nouveau.py "$LX" || exit 1
N=$LX/drivers/gpu/drm/nouveau
# the flag file: amd.flags with the per-driver names swapped for nouveau's
NF=$X/nouveau.flags
grep -v -e 'KBUILD_MODNAME' -e 'LINUXKPI_PARAM_PREFIX' -e 'DRM_SYSCTL_PARAM_PREFIX' amd.flags > "$NF"
printf '%s\n' '-DKBUILD_MODNAME="nouveau"' '-DLINUXKPI_PARAM_PREFIX=nouveau_' '-DDRM_SYSCTL_PARAM_PREFIX=_nouveau' >> "$NF"
{ /opt/homebrew/bin/python3 nouveausrc.py "$LX" $(cat override/nouveau/nouveau.configs) | grep -v -e '/nouveau_platform.c$'
  ls "$X"/override/nouveau/*.c; } | sort > srcs-nouveau.txt
# the xe rule: no GPL-SPDX file in the build (headers and the uapi files nouveau includes too)
{ for h in drm/drm.h drm/drm_mode.h drm/drm_fourcc.h drm/nouveau_drm.h; do echo "$LX/include/uapi/$h"; done; cat srcs-nouveau.txt; } > srcs-nouveau.gpl
/opt/homebrew/bin/python3 n1_gplcheck.py "$N" srcs-nouveau.gpl || exit 7
n=$(wc -l < srcs-nouveau.txt | tr -d ' ')
rm -rf obj-nouveau logs-nouveau; mkdir -p obj-nouveau logs-nouveau
one() {
    f=$1; b=$(echo "${f#$NX_LX/drivers/gpu/drm/nouveau/}" | sed "s|^$NMX_XKPI/override/nouveau/|nmx/|" | tr '/' '_')
    NMX_FLAGS=$NMX_XKPI/nouveau.flags NMX_OBJ=$NMX_XKPI/obj-nouveau/$b.o ./cc.sh "$f" -isystem "$NX_LX/include/uapi" -I"$NX_N" -I"$NX_N/include" -I"$NX_N/nvkm" -I"$NX_N/include/nvkm" \
        -isystem "$NMX_XKPI/override/nouveau/stubs" -include "$NMX_XKPI/override/nouveau/nmx_nouveau_config.h" > "logs-nouveau/$b.log" 2>&1 || touch "logs-nouveau/$b.failed"
}
export -f one; export NMX_XKPI=$X NX_LX=$LX NX_N=$N
xargs -P 8 -I{} bash -c 'one "$@"' _ {} < srcs-nouveau.txt
bad=$(find logs-nouveau -name "*.failed" | wc -l | tr -d ' ')
have=$(ls obj-nouveau/*.o 2>/dev/null | wc -l | tr -d ' ')
echo "sources: $n  compiled: $((n - bad))  failed: $bad  objects: $have"
[ "$bad" = 0 ] && [ "$have" = "$n" ] || { for f in $(find logs-nouveau -name "*.failed"); do grep -h -m3 "error:" "${f%.failed}.log"; done | head -30; echo "STOP: nouveau did not compile completely (a partial object set links as 'clean')"; exit 5; }
bash ./warn_ceiling.sh nmxgpu-nouveau "$(cat logs-nouveau/*.log | grep -c 'warning:')" || exit 4
