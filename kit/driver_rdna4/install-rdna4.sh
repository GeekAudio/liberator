#!/bin/bash
# install-rdna4.sh - graphics for a Radeon RX 9000 card (RDNA 4) on macOS 27.2.
#
# Apple has no driver for these cards on any macOS. This package carries the community RDNA4 driver (the RDNA4 macOS
# driver contributors, MIT; its parts and their licences are in LICENSES beside this script) so that the card is
# driven without that driver being installed in macOS 26 first.
#
#   install-rdna4.sh --payload DIR --system VOLUME --data VOLUME [--esp DIR] --dry-run|--apply|--uninstall
#
# Run by Golden Gate as root, from macOS 26 against the macOS 27 volumes or on macOS 27 itself, like the other packages.
# What it does:
#   1. hands the card's two kernel drivers (RDNA4FB, Navi48Accel) to the Apple-path installer beside this package
#      (--kit-kexts), which links them with the audio driver into the auxiliary collection and places its loader;
#   2. places the Metal driver, its shader translate service and the list of programs it serves, and the video
#      decoder plug-in;
#   3. leaves a marker the login gate reads, so that the login window and every program of the session get the card's
#      Metal device.
# The card's start-up driver (Navi48Bringup27.kext) is not placed here: Golden Gate stages it with the other start-up
# drivers. A dry run changes nothing. Nothing is placed unless step 1 ended well.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
say() { echo "  $*"; }
die() { echo "STOP $*" >&2; exit 1; }
PAYLOAD=""; SYS=""; DATA=""; MODE=""; PASS=()
APPLE=""                               # the Apple-path installer; beside this package unless a test names a stand-in
while [ $# -gt 0 ]; do case "$1" in
  --payload) PAYLOAD=${2:-}; shift;; --system) SYS=${2:-}; shift;; --data) DATA=${2:-}; shift;; --esp) PASS+=(--esp "${2:-}"); shift;;
  --dry-run|--apply|--uninstall) MODE=$1;; --kdk|--kdk-keep) PASS+=("$1" "${2:-}"); shift;;
  # test-hook-begin
  --apple-installer) APPLE=${2:-}; shift;;
  # test-hook-end
  *) die "unknown argument $1. Nothing was changed";;
esac; shift; done
[ -n "$MODE" ] || die "say --dry-run, --apply or --uninstall. Nothing was changed"
[ -n "$PAYLOAD" ] && [ -d "$PAYLOAD/payload" ] || die "--payload must name this package's folder. Nothing was changed"
[ -n "$SYS" ] && [ -d "$SYS/System/Library" ] || die "--system must name the mounted macOS 27 system volume"
[ -n "$DATA" ] && [ -d "$DATA" ] || die "--data must name the mounted macOS 27 data volume"
P="$PAYLOAD/payload"; SYS=${SYS%/}; DATA=${DATA%/}
# On macOS 27 itself both volumes are "/", which the line above makes empty: the paths below still hold, and the
# Apple-path installer is given "/" back (it refuses an empty --system).
AVOL=(--system "${SYS:-/}" --data "${DATA:-/}")
[ -n "$APPLE" ] || APPLE="$PAYLOAD/../driver_apple/install-apple.sh"
# Files root must own are given to root only when this runs as root: Golden Gate always does, a test does not.
own() { [ "$(id -u)" = 0 ] || return 0; chown "$@"; }

GB="$DATA/Library/GPUBundles"; LD="$DATA/Library/LaunchDaemons"; N="$DATA/usr/local/navi48"
VP="$SYS/System/Library/Video/Plug-Ins/Navi48AV1Decoder.bundle"
AS="$DATA/Library/Application Support/Navi48"; V="$DATA/private/var/tmp"
MARK="$DATA/Library/NullMoth/rdna4"    # the login gate (lw-gate.sh) reads this
JOBS="com.navi48.translate.plist com.rdna4.apps27.plist"

if [ "$MODE" = --uninstall ]; then
  echo "STEP removing the RX 9000 driver from macOS 27"
  rm -rf "$GB/Navi48Metal.bundle" "$GB/Navi48Metal.metal4-family" "$GB/Navi48Metal.metal4-on" "$N" "$VP" "$AS/allow-root-27" \
    "$V/n48m-noshadow" "$MARK"
  for j in $JOBS; do rm -f "$LD/$j"; done
  [ -f "$APPLE" ] || die "the Apple-path installer is not beside this package; the kernel drivers were left in place"
  exec /bin/bash "$APPLE" --payload "${APPLE%/*}" "${AVOL[@]}" ${PASS[@]+"${PASS[@]}"} --uninstall
fi

echo "STEP checking the RX 9000 package"
MAN="$PAYLOAD/MANIFEST"; [ -f "$MAN" ] || die "the package has no MANIFEST. Nothing was changed"
n=0
while read -r kind mode sum path; do
  case "$kind" in F) ;; *) continue;; esac
  [ "$(md5 -q "$P$path" 2>/dev/null)" = "$sum" ] || die "$path does not match the package's MANIFEST. Nothing was changed"
  n=$((n + 1))
done < "$MAN"
[ "$n" -gt 0 ] || die "the package's MANIFEST lists no file. Nothing was changed"
say "$n package files match MANIFEST"
MB="$P/Library/GPUBundles/Navi48Metal.bundle"
for f in "$P/Library/Extensions/RDNA4FB.kext/Contents/Info.plist" "$P/Library/Extensions/Navi48Accel.kext/Contents/Info.plist" \
  "$MB/Contents/MacOS/Navi48Metal" "$MB/Contents/Resources/libn48xlate.dylib" "$P/usr/local/navi48/python/bin/python3.12" \
  "$P/usr/local/navi48/apps/n48apps27.sh" "$P/Library/LaunchDaemons/com.navi48.translate.plist" \
  "$P/Library/LaunchDaemons/com.rdna4.apps27.plist"; do
  [ -e "$f" ] || die "the package lacks ${f#$P}. Nothing was changed"
done
# The Metal driver is loaded by WindowServer, which is killed for a bundle whose seal does not hold.
/usr/bin/codesign --verify --strict "$MB" >/dev/null 2>&1 || die "the Metal driver's seal does not hold. Nothing was changed"
[ -f "$APPLE" ] || die "the Apple-path installer is not beside this package (${APPLE}); it links the card's kernel drivers. Nothing was changed"
# The service and its jobs run as root from /usr/local/navi48. Intel Homebrew gives /usr/local to one user on many Macs,
# and that user could swap the folder for one of their own, which root would then run. Only a folder root alone can
# write is used.
for d in "$DATA/usr" "$DATA/usr/local"; do
  [ -e "$d" ] || [ -L "$d" ] || continue
  [ -d "$d" ] && [ ! -L "$d" ] || die "${d#"$DATA"} is not a folder. Nothing was changed"
  o=$(stat -f %u "$d"); m=$(stat -f %Lp "$d")
  { [ "$o" = 0 ] || [ "$o" = "$(id -u)" ]; } && [ $(( 0$m & 022 )) = 0 ] || die "${d#"$DATA"} can be written by a user (owner $(stat -f %Su "$d"), mode $m), and the driver's service would run from it as root. Give it back to root (sudo chown root:wheel ${d#"$DATA"}; sudo chmod go-w ${d#"$DATA"}; Homebrew keeps its own folders inside it), then run Golden Gate again. Nothing was changed"
done

# The names the service's Python is started by (made at install, below), each with the file it stands for. Every file
# is checked here, before the kernel drivers are linked, so a package that lacks one changes nothing.
PYLINKS='bin/2to3	2to3-3.12
bin/idle3	idle3.12
bin/pydoc3	pydoc3.12
bin/python	python3.12
bin/python3	python3.12
bin/python3-config	python3.12-config
lib/pkgconfig/python3-embed.pc	python-3.12-embed.pc
lib/pkgconfig/python3.pc	python-3.12.pc
share/man/man1/python.1	python3.12.1
share/man/man1/python3.1	python3.12.1'
while IFS='	' read -r l t; do
  [ -e "$P/usr/local/navi48/python/${l%/*}/$t" ] || die "the service's Python lacks ${l%/*}/$t. Nothing was changed"
done <<< "$PYLINKS"

echo "STEP the card's kernel drivers"
/bin/bash "$APPLE" --payload "${APPLE%/*}" "${AVOL[@]}" ${PASS[@]+"${PASS[@]}"} \
  --kit-kexts "$P/Library/Extensions" "$MODE" || die "the kernel drivers were not set up, so nothing else of the RX 9000 driver was placed"
if [ "$MODE" = --dry-run ]; then
  say "would place: the Metal driver, its translate service and program list, the video decoder plug-in, the login gate's marker"
  echo "OK   dry run: nothing was changed"; exit 0
fi

# From here the card's kernel drivers are in the auxiliary collection, and the next start of macOS 27 loads them. A stop
# says so, so that the install is finished or taken away before that start.
die() { echo "STOP $*. The card's kernel drivers are already linked for macOS 27: run this install again, or remove it, before starting macOS 27" >&2; exit 1; }

echo "STEP placing the Metal driver and its services"
mkdir -p "$GB" "$LD" "$AS" "$V" "${MARK%/*}" "${VP%/*}" || die "could not make the folders"
rm -rf "$GB/Navi48Metal.bundle.new" && /usr/bin/ditto "$MB" "$GB/Navi48Metal.bundle.new" || die "could not copy the Metal driver"
# By rename: on macOS 27 itself the window server may have this bundle mapped while the install runs.
rm -rf "$GB/Navi48Metal.bundle.old" && { [ ! -e "$GB/Navi48Metal.bundle" ] || mv "$GB/Navi48Metal.bundle" "$GB/Navi48Metal.bundle.old"; } \
  && mv "$GB/Navi48Metal.bundle.new" "$GB/Navi48Metal.bundle" || die "could not place the Metal driver"
rm -rf "$GB/Navi48Metal.bundle.old"
own -R root:wheel "$GB/Navi48Metal.bundle"
/usr/bin/codesign --verify --strict "$GB/Navi48Metal.bundle" >/dev/null 2>&1 || die "the placed Metal driver's seal does not hold"
for m in Navi48Metal.metal4-family Navi48Metal.metal4-on; do : > "$GB/$m" && chmod 644 "$GB/$m" || die "could not write $m"; own root:wheel "$GB/$m"; done
: > "$AS/allow-root-27" || die "could not write the driver's marker"; own root:wheel "$AS/allow-root-27"
rm -rf "$N.new" && mkdir -p "${N%/*}" && /usr/bin/ditto "$P/usr/local/navi48" "$N.new" || die "could not copy the translate service"
# The service's Python is carried without its links (a kit holds none): the names its programs are started by are made
# here, each beside the file it stands for. The job starts python/bin/python3.
while IFS='	' read -r l t; do
  [ -n "$l" ] || continue
  rm -f "$N.new/python/$l"; ln -s "$t" "$N.new/python/$l" || die "could not make python/$l"
done <<< "$PYLINKS"
rm -rf "$N.old" && { [ ! -e "$N" ] || mv "$N" "$N.old"; } && mv "$N.new" "$N" || die "could not place the translate service"
rm -rf "$N.old"
# launchd refuses a program that still carries the quarantine flag of a download
xattr -dr com.apple.quarantine "$N" "$GB/Navi48Metal.bundle" 2>/dev/null || true
# the service loads the same translator the Metal driver holds: one copy, taken from the bundle that was just sealed
cp "$GB/Navi48Metal.bundle/Contents/Resources/libn48xlate.dylib" "$N/libn48xlate.dylib" && chmod 755 "$N/libn48xlate.dylib" \
  || die "could not place the translator"
own -R root:wheel "$N"
for j in $JOBS; do cp "$P/Library/LaunchDaemons/$j" "$LD/$j" && chmod 644 "$LD/$j" || die "could not place $j"; own root:wheel "$LD/$j"; done
# The driver looks for these three names in /private/var/tmp, which every user can write. Whatever is already there may
# be a link someone left pointing elsewhere, so nothing found there is followed: a link, or a folder that is not the
# service's own, is removed and made fresh, and the marker is always made new and only if the name is free.
vt_dir() {
  if [ -L "$1" ] || [ ! -d "$1" ] || { [ "$(id -u)" = 0 ] && [ "$(stat -f %Su "$1" 2>/dev/null)" != nobody ]; }; then
    rm -rf "$1"; mkdir "$1" || return 1
  fi
  [ -d "$1" ] && [ ! -L "$1" ] || return 1
  own -h nobody:wheel "$1"
}
vt_marker() {
  rm -rf "$1"; ( set -o noclobber; : > "$1" ) 2>/dev/null || return 1
  [ -f "$1" ] && [ ! -L "$1" ] || return 1
  own -h root:wheel "$1"
}
vt_dir "$V/n48m-spv" && vt_dir "$V/n48m-translate-state" || die "could not make the translate service's folders safely"
vt_marker "$V/n48m-noshadow" || die "could not write the driver's marker in $V safely"
if [ -d "$P/System/Library/Video/Plug-Ins/Navi48AV1Decoder.bundle" ]; then
  rm -rf "$VP" && /usr/bin/ditto "$P/System/Library/Video/Plug-Ins/Navi48AV1Decoder.bundle" "$VP" && own -R root:wheel "$VP" \
    && say "video decoder plug-in placed (AV1 and VP9 on the card)" || say "the video decoder plug-in could not be placed: video decodes on the processor"
fi
# This driver shows frames through IOPresentment; a CoreDisplay setting another graphics path wrote would turn that off.
CD="$DATA/Library/Preferences/com.apple.CoreDisplay.plist"
[ -f "$CD" ] && /usr/libexec/PlistBuddy -c 'Delete :useIOP_onAMD' "$CD" >/dev/null 2>&1 && say "CoreDisplay useIOP_onAMD removed"
# The community package's own keeper and re-link helper would link the collection again behind this installer.
for j in com.rdna4.fix27.plist com.rdna4.keep27.plist; do [ -f "$LD/$j" ] && rm -f "$LD/$j" && say "removed the community package's $j (this package replaces it)"; done
rm -rf "$DATA/Library/RDNA4"
: > "$MARK" && chmod 644 "$MARK" || die "could not write the login gate's marker"; own root:wheel "$MARK"
say "installed; restart into macOS 27 to finish"
echo "OK   the RX 9000 driver is set up"
