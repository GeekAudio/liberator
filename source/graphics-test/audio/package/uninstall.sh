#!/bin/bash
# NMXAudio uninstaller: run as root (sudo ./uninstall.sh). Removes NMXAudio.kext and rebuilds the auxiliary kernel
# collection from what is left in /Library/Extensions; the previous collection comes back if that fails. Restart after.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
EXT=/Library/Extensions; KC=/Library/KernelCollections/AuxiliaryKernelExtensions.kc
KB=/System/Library/KernelCollections/BootKernelExtensions.kc; KS=/System/Library/KernelCollections/SystemKernelExtensions.kc
die() { echo "STOP: $*" >&2; exit 1; }

[ "$(id -u)" -eq 0 ] || die "run with sudo"
[ -d "$EXT/NMXAudio.kext" ] || { echo "NMXAudio is not installed"; exit 0; }
T=$(mktemp -d /private/var/tmp/nmxaudio-remove.XXXXXX) || die "no scratch directory"
ditto "$EXT/NMXAudio.kext" "$T/NMXAudio.kext" || die "could not back up NMXAudio.kext"
HAD_KC=0; [ ! -f "$KC" ] || { cp -p "$KC" "$T/aux.kc" && HAD_KC=1; } || die "could not back up the auxiliary collection"
NEW="$KC.nmxaudio-new"
restore() { rm -f "$NEW"; rm -rf "$EXT/NMXAudio.kext"; ditto "$T/NMXAudio.kext" "$EXT/NMXAudio.kext"; [ "$HAD_KC" = 0 ] || cp -p "$T/aux.kc" "$KC"; }
rm -rf "$EXT/NMXAudio.kext" || { restore; die "could not remove NMXAudio.kext"; }
if ls -d "$EXT"/*.kext >/dev/null 2>&1; then
  KARG=(--allow-missing-kdk); [ -f /System/Library/Kernels/kernel ] && KARG+=(--kernel /System/Library/Kernels/kernel)
  kmutil create -n aux --volume-root / "${KARG[@]}" -B "$KB" -S "$KS" --repository "$EXT" -A "$NEW" -z > "$T/kmutil.log" 2>&1 \
    || { tail -20 "$T/kmutil.log"; restore; die "the kernel collection rebuild failed (log above); NMXAudio is still installed"; }
  mv -f "$NEW" "$KC" || { restore; die "could not put the new collection in place; NMXAudio is still installed"; }
else
  rm -f "$KC"   # nothing left to collect
fi
rm -rf "$T"
echo "NMXAudio removed - restart to finish"
