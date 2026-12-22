#!/bin/bash
# legacy-27.sh: makes the experimental Maxwell/Pascal kernel collection for macOS 27 on the user's machine, from macOS 26.
# usage: legacy-27.sh --payload <this driver package> --system <macOS 27 system volume> --out <new folder>
#
# The kit cannot carry NVIDIA's web driver, so it is fetched here, as 1401's Maxwell/Pascal kit does: NVIDIA's own
# package (the pin below), checked by size and SHA-256 before anything is read from it. Its four resource-manager
# extensions, NVIDIA's OS lock set to the macOS 27 build being set up, and NullMoth's bridge from this package
# (legacy/NVRMLegacy.kext) are linked with the package's six NullMoth extensions into one auxiliary collection by this
# macOS's kmutil (macOS 27's own kmutil does not link x86_64 collections), against the macOS 27 volume's kernel and its
# boot and system collections. kmutil inspect must then list all eleven.
#
# --out becomes a copy of this package with payload-legacy/ and MANIFEST-legacy added, which install-driver.sh installs
# with --legacy-nvidia. Nothing outside --out is written; the package itself is never changed. Exit 0 and a last line
# "LEGACY_OK <out>" only when every step passed; any failure is one line "LEGACY_FAIL <why>" and exit 1.
set -u
umask 022
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
PB=/usr/libexec/PlistBuddy
# NVIDIA's last web driver for Macs (High Sierra 10.13.6, 17G14042), still served by NVIDIA (1401: package/legacyrm/legacyrm_pins.sh)
LEGACYRM_PKG_NAME=WebDriver-387.10.10.10.40.140.pkg
LEGACYRM_PKG_URL=https://images.nvidia.com/mac/pkg/387/WebDriver-387.10.10.10.40.140.pkg
LEGACYRM_PKG_SHA=a877c0ef81fbbb4d42bee6c1de063fff47d610a5397ffc6ce7617f28269bfe73
LEGACYRM_PKG_SIZE=63950155
FETCH_MAX=900   # seconds for the whole download (64 MB)
# The eleven extensions of the collection and the bundle identifier each must carry.
NM_KEXTS="NVRMFB:com.nullmoth.NVRMFB NVAccel:com.nullmoth.NVAccel NVRMAGDC:com.nullmoth.NVRMAGDC NMXAudio:com.nullmoth.NMXAudio RTW89Bridge:com.nullmoth.RTW89Bridge RTW89Wifi:com.nullmoth.RTW89Wifi"
NV_KEXTS="NVDAStartupWeb:com.nvidia.NVDAStartupWeb NVDAResmanWeb:com.nvidia.web.NVDAResmanWeb NVDAGM100HalWeb:com.nvidia.web.NVDAGM100HalWeb NVDAGP100HalWeb:com.nvidia.web.NVDAGP100HalWeb"
BRIDGE="NVRMLegacy:com.nullmoth.NVRMLegacy"
KC=/Library/KernelCollections/AuxiliaryKernelExtensions.kc

fail() { echo "LEGACY_FAIL $*"; exit 1; }
say() { echo "  $*"; }
# >>> common.sh fetch
# fetch URL DEST [SHA256] [MAX_SECONDS]: download to DEST.part with a connect timeout and an overall time limit
# (default 300 s), check the SHA-256 when one is given, then move it to DEST. A failed or mismatching download leaves
# no DEST and no DEST.part. Returns 0 only for a complete, verified file.
fetch() {
  local url=$1 dest=$2 want=${3:-} max=${4:-300} got
  rm -f "$dest.part"
  curl -fsSL --retry 4 --retry-delay 3 --connect-timeout 15 --max-time "$max" -o "$dest.part" "$url" || { rm -f "$dest.part"; return 1; }
  if [ -n "$want" ]; then
    got=$(shasum -a 256 "$dest.part" | cut -d' ' -f1)
    [ "$got" = "$want" ] || { rm -f "$dest.part"; return 1; }
  fi
  mv -f "$dest.part" "$dest"
}
# fetch_any DEST SHA256 URL...: the first URL that gives a complete, verified file wins (a mirror fallback).
fetch_any() {
  local dest=$1 want=$2 u; shift 2
  for u in "$@"; do fetch "$u" "$dest" "$want" && return 0; done
  return 1
}
# <<< common.sh fetch

PAY=""; SYS=""; OUT=""
while [ $# -gt 0 ]; do
  case "$1" in
    --payload) PAY=${2:-}; shift;; --system) SYS=${2:-}; shift;; --out) OUT=${2:-}; shift;;
    *) fail "usage: legacy-27.sh --payload <driver package> --system <macOS 27 system volume> --out <new folder>";;
  esac; shift
done
PAY=${PAY%/}; SYS=${SYS%/}; OUT=${OUT%/}
[ "$(id -u)" = 0 ] || fail "run as root"
[ -n "$PAY" ] && [ -n "$SYS" ] && [ -n "$OUT" ] || fail "give --payload, --system and --out"
[ -f "$PAY/MANIFEST" ] && [ -d "$PAY/payload" ] || fail "$PAY is not the driver package"
[ -d "$PAY/legacy/NVRMLegacy.kext" ] && [ ! -L "$PAY/legacy/NVRMLegacy.kext" ] || fail "this driver package carries no Maxwell/Pascal bridge (legacy/NVRMLegacy.kext)"
[ ! -e "$OUT" ] && [ ! -L "$OUT" ] || fail "$OUT exists already"
BUILD=$(/usr/bin/plutil -extract ProductBuildVersion raw -o - "$SYS/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)
printf '%s' "$BUILD" | grep -Eq '^[0-9]+[A-Z][0-9]+[a-z]?$' || fail "the macOS 27 volume's build could not be read ($SYS)"
KER=$SYS/System/Library/Kernels/kernel
BKC=$SYS/System/Library/KernelCollections/BootKernelExtensions.kc
SKC=$SYS/System/Library/KernelCollections/SystemKernelExtensions.kc
for f in "$KER" "$BKC" "$SKC"; do [ -f "$f" ] && [ ! -L "$f" ] || fail "the macOS 27 volume has no $f"; done
W=$(mktemp -d /private/var/tmp/nm-legacy27.XXXXXX) || fail "no work folder"
chmod 700 "$W"; trap 'rm -rf "$W"' EXIT
mkdir -p "$OUT" && chmod 700 "$OUT" || fail "could not make $OUT"
OK=0; trap 'rm -rf "$W"; [ "$OK" = 1 ] || rm -rf "$OUT"' EXIT

echo "== 1. NVIDIA's web driver package, from NVIDIA"
PKGF=$W/$LEGACYRM_PKG_NAME
fetch "$LEGACYRM_PKG_URL" "$PKGF" "" "$FETCH_MAX" || fail "the download from NVIDIA did not complete ($LEGACYRM_PKG_URL)"
[ "$(stat -f %z "$PKGF" 2>/dev/null)" = "$LEGACYRM_PKG_SIZE" ] || fail "NVIDIA's package is not the pinned size ($LEGACYRM_PKG_SIZE bytes)"
[ "$(shasum -a 256 "$PKGF" | cut -d' ' -f1)" = "$LEGACYRM_PKG_SHA" ] || fail "NVIDIA's package does not match the pinned SHA-256"
say "$LEGACYRM_PKG_NAME matches the pin"

echo "== 2. its four resource-manager extensions"
pkgutil --expand-full "$PKGF" "$W/x" >/dev/null 2>&1 || fail "pkgutil could not expand NVIDIA's package"
SRC=$(ls -d "$W"/x/*NVWebDrivers.pkg/Payload/Library/Extensions 2>/dev/null | head -n 1)
[ -n "$SRC" ] && [ -d "$SRC" ] || fail "NVIDIA's package has no Extensions folder where expected"
REPO=$W/repo; mkdir -p "$REPO" || fail "no repository folder"
take() {  # take <folder holding name.kext> <name:id ...>
  local from=$1 e n id got; shift
  for e in "$@"; do n=${e%%:*}; id=${e#*:}
    [ -d "$from/$n.kext" ] && [ ! -L "$from/$n.kext" ] || fail "$n.kext is missing from $from"
    [ -z "$(find "$from/$n.kext" -type l -print -quit)" ] || fail "$n.kext holds a symbolic link"
    got=$("$PB" -c 'Print :CFBundleIdentifier' "$from/$n.kext/Contents/Info.plist" 2>/dev/null)
    [ "$got" = "$id" ] || fail "$n.kext is $got, not $id"
    cp -Rp "$from/$n.kext" "$REPO/" || fail "could not copy $n.kext"
  done; }
# shellcheck disable=SC2086 # one name:id per word
take "$SRC" $NV_KEXTS

echo "== 3. NVIDIA's OS lock set to macOS 27 build $BUILD"
"$PB" -c "Set :IOKitPersonalities:NVDAStartup:NVDARequiredOS $BUILD" "$REPO/NVDAStartupWeb.kext/Contents/Info.plist" >/dev/null 2>&1 \
  || fail "NVDARequiredOS is not where NVIDIA's NVDAStartupWeb keeps it"
[ "$("$PB" -c 'Print :IOKitPersonalities:NVDAStartup:NVDARequiredOS' "$REPO/NVDAStartupWeb.kext/Contents/Info.plist" 2>/dev/null)" = "$BUILD" ] \
  || fail "NVDARequiredOS did not take the value $BUILD"
codesign -f -s - "$REPO/NVDAStartupWeb.kext" >/dev/null 2>&1 || fail "NVDAStartupWeb could not be signed again after the change"

echo "== 4. NullMoth's bridge and the package's own extensions"
# shellcheck disable=SC2086
take "$PAY/legacy" $BRIDGE
# shellcheck disable=SC2086
take "$PAY/payload/Library/Extensions" $NM_KEXTS
chown -R root:wheel "$REPO" && chmod -R go-w "$REPO" || fail "the repository could not be made root's"

echo "== 5. the collection, linked by this macOS's kmutil against macOS 27 $BUILD"
IDS=(); for e in $NM_KEXTS $NV_KEXTS $BRIDGE; do IDS+=(-b "${e#*:}"); done
kmutil create -n aux -a x86_64 --allow-missing-kdk --build "$BUILD" -z --no-authentication --kernel "$KER" -B "$BKC" -S "$SKC" \
  --repository "$REPO" -x "${IDS[@]}" -A "$W/aux.kc" > "$W/kmutil.log" 2>&1 || fail "kmutil could not link the collection: $(tail -n 1 "$W/kmutil.log" | cut -c1-200)"
[ -s "$W/aux.kc" ] || fail "kmutil made no collection"
INS=$(kmutil inspect -a x86_64 -A "$W/aux.kc" 2>/dev/null) || fail "kmutil could not read the collection back"
for e in $NM_KEXTS $NV_KEXTS $BRIDGE; do
  printf '%s\n' "$INS" | grep -Fwq -- "${e#*:}" || fail "the collection does not list ${e#*:}"
done
say "the collection lists all eleven extensions"

echo "== 6. the package copy with the collection added"
# a clone where the file system can make one (same volume: no extra space), a plain copy otherwise
cp -Rpc "$PAY/." "$OUT/" 2>/dev/null || { rm -rf "${OUT:?}"/* "${OUT:?}"/.[!.]* 2>/dev/null; cp -Rp "$PAY/." "$OUT/"; } || fail "could not copy the package"
rm -rf "$OUT/payload-legacy" "$OUT/MANIFEST-legacy"
L=$OUT/payload-legacy
mkdir -p "$L/Library/Extensions" "$L$(dirname "$KC")" || fail "no payload-legacy folder"
for e in $NV_KEXTS $BRIDGE; do cp -Rp "$REPO/${e%%:*}.kext" "$L/Library/Extensions/" || fail "could not copy ${e%%:*}.kext"; done
cp -p "$W/aux.kc" "$L$KC" && chmod 744 "$L$KC" || fail "could not copy the collection"
( cd "$L" && find . -type f -print | sort ) | while IFS= read -r f; do p=${f#.}
  m=$(stat -f %Lp "$L$p"); case "$m" in [0-7][0-7][0-7]) ;; *) m=644;; esac
  printf 'F %s %s %s\n' "$m" "$(/sbin/md5 -q "$L$p")" "$p"
done > "$OUT/MANIFEST-legacy" || fail "could not write MANIFEST-legacy"
[ -n "$(find "$L" -type l -print -quit)" ] && fail "payload-legacy holds a symbolic link"
chown -R root:wheel "$OUT" && chmod -R go-w "$OUT" || fail "the package copy could not be made root's"
OK=1
echo "LEGACY_OK $OUT"
