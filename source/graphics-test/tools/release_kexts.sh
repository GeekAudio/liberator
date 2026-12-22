#!/bin/bash
# release_kexts.sh <nmx-git-rev> <driver-checkout> <work-dir> [tahoe-host]
# Builds NMXGPU.kext, NMXNPU.kext and NMXAccel.kext (macOS 15 and 26) from a COMMITTED revision of this repository, on the build Mac
# (an Apple-silicon Mac: Xcode 26 SDK, the shared upstream trees in /opt/nullmoth/build/gpu-src: kpi/drm-kmod, kpi/freebsd-src, linux-6.14, and
# the 620 RM tree in /opt/nullmoth/build/rm620/ogkm-620.70.06 for NMXAccel).
#   <driver-checkout>  a checkout of the NullMoth driver repository at the revision this release pins (kexts/NVRM is NMXAccel's source)
# The compile scripts build in $NMX_XKPI (default /opt/nullmoth/build/gpu-src/xkpi); this script sets it to the work copy, so the
# build never touches another copy's objects. Optional tahoe-host: runs tools/prove_tahoe_kmutil.sh there
# (a macOS 26 Mac with passwordless sudo reachable by ssh from the build Mac; it writes only a scratch directory) on the kexts just built;
# without it, copy out/NMXGPU.kext, out/NMXNPU.kext and out/accel/26/NMXAccel.kext to that Mac and run the proof there.
set -euo pipefail
REV=${1:?nmx git rev}; DRV=${2:?driver checkout}; W=${3:?work dir}; PROVE=${4:-}
HERE=$(cd "$(dirname "$0")/.." && pwd)
rm -rf "$W"; mkdir -p "$W"
git -C "$HERE" archive "$REV" | tar -x -C "$W"
mkdir -p "$W/driver"
if git -C "$DRV" rev-parse --git-dir >/dev/null 2>&1; then git -C "$DRV" archive HEAD kexts/NVRM | tar -x -C "$W/driver"; else cp -R "$DRV/kexts" "$W/driver/"; fi   # a plain directory holding kexts/NVRM also works
cd "$W/xkpi"
export NMX_XKPI="$W/xkpi"   # every compile script builds in the work copy
chmod +x *.sh kext/*.sh kext-npu/*.sh
./tree-setup.sh
export NMX_NOUVEAU=1   # the release NMXGPU carries nouveau (opt-in at run time: nmxnvidia boot argument)
mkdir -p obj obj-i915 obj-xe lkobj srcobj xnuobj logs lklogs "$W/out"
for s in all.sh all-i915.sh all-xe.sh rt.sh all-nouveau.sh all-npucore.sh all-npu.sh; do
  echo "== $s"; ./$s 2>&1 | grep -E "^(sources|runtime|npu fork|xe fork|STOP)" || true
done
./kext/build.sh "$W/out" | tail -1
./kext-npu/build.sh "$W/out" | tail -1
OGKM=${OGKM:-/opt/nullmoth/build/rm620/ogkm-620.70.06} bash "$W/accel/nmxaccel_build_all.sh" "$W/driver/kexts/NVRM" "$W/out/accel" | tail -3
echo "built from nmx $(git -C "$HERE" rev-parse --short "$REV") and driver $(git -C "$DRV" rev-parse --short HEAD 2>/dev/null || echo "$DRV")"
if [ -n "$PROVE" ]; then
  K=$(mktemp -d /private/var/tmp/nmx-kx26.XXXXXX)
  cp -R "$W/out/NMXGPU.kext" "$W/out/NMXNPU.kext" "$W/out/accel/26/NMXAccel.kext" "$K/"
  tar -cf - -C "$(dirname "$K")" "$(basename "$K")" | ssh "$PROVE" "rm -rf /tmp/kx26 && mkdir -p /tmp/kx26 && tar -xf - -C /tmp/kx26 --strip-components=1"
  scp -q "$HERE/tools/prove_tahoe_kmutil.sh" "$PROVE:/tmp/prove_tahoe_kmutil.sh"
  ssh "$PROVE" "bash /tmp/prove_tahoe_kmutil.sh /tmp/kx26" | tail -6
  rm -rf "$K"
fi
