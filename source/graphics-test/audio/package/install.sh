#!/bin/bash
# NMXAudio installer: run as root from the unpacked package (sudo ./install.sh).
# macOS 26 ships no HD Audio driver, so a PC on it has no sound device. This puts NMXAudio.kext in /Library/Extensions
# and rebuilds the auxiliary kernel collection from that folder, so every other kext already there stays in it.
# The previous collection is kept and put back if anything fails. Restart afterwards.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
HERE=$(cd "$(dirname "$0")" && pwd)
EXT=/Library/Extensions; KC=/Library/KernelCollections/AuxiliaryKernelExtensions.kc
KB=/System/Library/KernelCollections/BootKernelExtensions.kc; KS=/System/Library/KernelCollections/SystemKernelExtensions.kc
die() { echo "STOP: $*" >&2; exit 1; }

[ "$(id -u)" -eq 0 ] || die "run with sudo"
[ "$(uname -m)" = x86_64 ] || die "Intel/x86_64 only"
v=$(sw_vers -productVersion); MAJ=${v%%.*}
[ "$MAJ" -ge 26 ] || die "macOS $v has its own HD Audio driver; NMXAudio is for macOS 26 and later. Nothing changed"
[ -f "$HERE/NMXAudio.kext/Contents/MacOS/NMXAudio" ] || die "NMXAudio.kext is not beside this script"
# --strict: a malformed line fails the check (without it shasum skips the line and still reports success)
if [ -f "$HERE/SHA256SUMS" ]; then
  (cd "$HERE" && shasum -a 256 --strict -c SHA256SUMS >/dev/null 2>&1) || die "the package does not match its SHA256SUMS - download it again"
fi
ioreg -r -c IOPCIDevice -l -w0 2>/dev/null | grep -q '"class-code" = <00030400>' || die "no HD Audio controller found on PCI"

T=$(mktemp -d /private/var/tmp/nmxaudio-install.XXXXXX) || die "no scratch directory"
NEW="$KC.nmxaudio-new"; HAD_KEXT=0; HAD_KC=0
restore() {
  rm -f "$NEW"
  rm -rf "$EXT/NMXAudio.kext"
  [ "$HAD_KEXT" = 0 ] || ditto "$T/NMXAudio.kext" "$EXT/NMXAudio.kext"
  [ "$HAD_KC" = 0 ] || cp -p "$T/aux.kc" "$KC"
}
[ ! -d "$EXT/NMXAudio.kext" ] || { ditto "$EXT/NMXAudio.kext" "$T/NMXAudio.kext" && HAD_KEXT=1; } || die "could not back up the installed NMXAudio"
[ ! -f "$KC" ] || { cp -p "$KC" "$T/aux.kc" && HAD_KC=1; } || die "could not back up the auxiliary collection"

rm -rf "$EXT/NMXAudio.kext" && ditto "$HERE/NMXAudio.kext" "$EXT/NMXAudio.kext" \
  && chown -R root:wheel "$EXT/NMXAudio.kext" && chmod -R 755 "$EXT/NMXAudio.kext" || { restore; die "could not copy NMXAudio.kext"; }

KARG=(--allow-missing-kdk); [ -f /System/Library/Kernels/kernel ] && KARG+=(--kernel /System/Library/Kernels/kernel)
kmutil create -n aux --volume-root / "${KARG[@]}" -B "$KB" -S "$KS" --repository "$EXT" -A "$NEW" -z > "$T/kmutil.log" 2>&1 \
  || { tail -20 "$T/kmutil.log"; restore; die "the kernel collection build failed (log above); nothing changed"; }
# every kext in /Library/Extensions that was in the old collection must be in the new one, and NMXAudio too
INS=$(kmutil inspect -a x86_64 -A "$NEW" 2>/dev/null) || { restore; die "cannot inspect the new collection; nothing changed"; }
printf '%s\n' "$INS" | grep -q 'com\.nullmoth\.NMXAudio' || { tail -20 "$T/kmutil.log"; restore; die "kmutil left NMXAudio out (log above); nothing changed"; }
if [ "$HAD_KC" = 1 ]; then
  for id in $(kmutil inspect -a x86_64 -A "$T/aux.kc" 2>/dev/null | grep -oE '^[A-Za-z0-9.-]+\.[A-Za-z0-9.-]+' | sort -u); do
    printf '%s\n' "$INS" | grep -q "^$id" || { restore; die "the new collection lost $id; nothing changed"; }
  done
fi
mv -f "$NEW" "$KC" || { restore; die "could not put the new collection in place; nothing changed"; }
rm -rf "$T"
echo "NMXAudio $(shasum -a 256 "$EXT/NMXAudio.kext/Contents/MacOS/NMXAudio" | cut -c1-8) installed - restart to load it"
