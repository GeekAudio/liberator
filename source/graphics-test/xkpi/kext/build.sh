#!/bin/bash
# kext/build.sh <out dir>: links NMXGPU.kext from the compiled port (obj = AMD/DRM/TTM, obj-i915 = Intel i915, obj-xe = Intel xe, lkobj = LinuxKPI runtime and
# the port's LinuxKPI-side files, srcobj = FreeBSD-on-xnu layer, xnuobj = IOKit glue and the kext itself).
set -euo pipefail
X=${NMX_XKPI:-/opt/nullmoth/build/gpu-src/xkpi}   # the build copy of xkpi/; set NMX_XKPI to build elsewhere
OUT=$1
# libkmod (the kext start/stop stubs) from acidanthera's MacKernelSDK (BSD-3, the commit VirtualSMC's set pins), built
# for an old macOS minimum: the SDK's own copy is built for the SDK's macOS and the linker notes it under a 15.0 target.
# The two copies hold the same code.
MKSDK=${NMX_MKSDK:-/opt/nullmoth/build/gpu-src/MacKernelSDK}
[ -f "$MKSDK/Library/x86_64/libkmod.a" ] || { echo "STOP: no MacKernelSDK libkmod.a under $MKSDK (set NMX_MKSDK)"; exit 1; }
cd "$X"
# nouveau (all-nouveau.sh): NMX_NOUVEAU=auto (default) links it when obj-nouveau/ exists, 1 requires it (a release), 0 leaves it out
NOUV=0
case "${NMX_NOUVEAU:-auto}" in
  0) ;;
  1) ls obj-nouveau/*.o >/dev/null 2>&1 || { echo "STOP: NMX_NOUVEAU=1 but obj-nouveau/ is empty (run all-nouveau.sh)"; exit 1; }; NOUV=1 ;;
  *) ls obj-nouveau/*.o >/dev/null 2>&1 && NOUV=1 ;;
esac
GLUE=xnu/nmx_kext.cpp; export NMX_CXXFLAGS=
if [ "$NOUV" = 1 ]; then
  # the IOKit glue that also claims Kepler to Volta NVIDIA devices, and only when nmxnvidia=<level> (or the nullmoth-gpu property) is set
  mkdir -p xnu-gen; python3 fork_nmx_kext_nvidia.py xnu/nmx_kext.cpp xnu-gen/nmx_kext.cpp || exit 1
  GLUE=xnu-gen/nmx_kext.cpp; export NMX_CXXFLAGS="-I$X/xnu"
fi
NMX_OBJ=$X/xnuobj/nmx_kext.o ./ccxx.sh "$GLUE" > xlog_nmx_kext.txt 2>&1 || { grep -A3 error: xlog_nmx_kext.txt | head -20; exit 1; }
# xe carries its own build of the Intel display code (compiled for xe_device), which would collide with i915's at link.
# So xe is first folded into one object that exports nothing: every xe symbol becomes local, xe's calls bind to its
# own copies, and it registers itself through the linker sets (SYSINIT/module params) like the other drivers.
: > xe.exp
xcrun ld -r -arch x86_64 obj-xe/*.o -exported_symbols_list xe.exp -o xe_all.o
# nouveau is isolated the same way: its nvkm/nvif/nouveau_* names stay inside its own object, its calls into the DRM core, TTM and
# LinuxKPI stay undefined and bind to the shared copies at the final link; the driver registers through the linker sets.
NOUVOBJ=; if [ "$NOUV" = 1 ]; then xcrun ld -r -arch x86_64 obj-nouveau/*.o -exported_symbols_list xe.exp -o nouveau_all.o && NOUVOBJ=nouveau_all.o || exit 1; fi
K="$OUT/NMXGPU.kext/Contents"
# rt.sh compiles every xnu/*.cpp, so NMXNPU's kext glue (its own kmod_info) is in xnuobj too: never part of this link
XNU=$(ls xnuobj/*.o | grep -v "/nmx_npu_kext\.o$")
mkdir -p "$K/MacOS"
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -fapple-kext -nostdlib -Xlinker -kext \
  obj/*.o obj-i915/*.o xe_all.o $NOUVOBJ lkobj/*.o srcobj/*.o $XNU -lkmodc++ -L"$MKSDK/Library/x86_64" -lkmod -lcc_kext -o "$K/MacOS/NMXGPU" 2> link.log || {
    grep -E "error|Undefined|duplicate" link.log | head -40; exit 1; }
bash "$X/warn_ceiling.sh" nmxgpu-link "$(grep -c 'warning' link.log || true)" link.log || exit 4
cp kext/Info.plist "$K/Info.plist"
if [ "$NOUV" = 1 ]; then
  # an NVIDIA personality beside the AMD and Intel ones (same bundle id and class; probe() refuses everything that is not opted in)
  python3 - "$K/Info.plist" <<'PY'
import plistlib, sys
p = plistlib.load(open(sys.argv[1], 'rb'))
# only the 21 Volta GV100 ids (the list in fork_nmx_kext_nvidia.py): the kext is never matched to any other NVIDIA card, so a Mac whose
# NVIDIA card runs on NVIDIA's driver does not even load it. (probe() still wants the nmxnvidia boot argument.)
ids = [0x1d81, 0x1d83, 0x1d84, *range(0x1db0, 0x1db9), 0x1dba, 0x1dbd, 0x1dbe, 0x1dc1, 0x1df0, 0x1df2, 0x1df4, 0x1df5, 0x1df6]
assert len(ids) == 21
nv = dict(p['IOKitPersonalities']['NMXGPUIntel']); nv['IOPCIPrimaryMatch'] = ' '.join('0x%04x10de' % i for i in ids)
p['IOKitPersonalities']['NMXGPUNVIDIA'] = nv
plistlib.dump(p, open(sys.argv[1], 'wb'))
PY
fi
echo "nouveau: $([ "$NOUV" = 1 ] && echo linked || echo "not linked")"
echo "NMXGPU $(shasum -a 256 "$K/MacOS/NMXGPU" | cut -c1-8) $(stat -f %z "$K/MacOS/NMXGPU") B"
