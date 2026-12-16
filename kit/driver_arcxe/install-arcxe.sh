#!/bin/bash
# install-arcxe.sh - graphics for an Intel Arc A-series card (A310, A380, A580, A750, A770: DG2) on macOS 27.2.
#
# Apple has no driver for these cards on any macOS. This package carries the community ArcXe driver (the ArcXe
# contributors, MIT; its parts and their licences are in LICENSES beside this script) so that the card is driven
# without that driver being installed in macOS 26 first. ArcXe is a port of the logic of Linux's xe driver in a kernel
# extension, Mesa's Intel Vulkan driver, and a Metal driver on top of it.
#
#   install-arcxe.sh --payload DIR --system VOLUME --data VOLUME [--esp DIR] --dry-run|--apply|--uninstall
#
# Run by Golden Gate as root, from macOS 26 against the macOS 27 volumes or on macOS 27 itself, like the other packages.
# What it does:
#   1. hands the card's two kernel drivers (ArcXe, ArcXeFB) to the Apple-path installer beside this package
#      (--kit-kexts), which links them with the audio driver into the auxiliary collection and places its loader;
#   2. places the Metal driver, the card's firmware, the settings the driver reads at every start and the list of
#      programs that get a Metal device;
#   3. leaves a marker that says this Mac was set up with this package.
# The boot argument the framebuffer driver needs (arcxefb=1) is not set here: Golden Gate stages it with the other boot
# arguments. A dry run changes nothing. Nothing is placed unless step 1 ended well.
#
# Which programs get the card (the environment variable GG_ARCXE_APPS, default none):
#   none    WindowServer only: the desktop is composited on the card, every other program runs as on a Mac without one
#   chrome  also Google Chrome's helper processes (the one program ArcXe was tried with); lets any user's processes
#           open the card (client-any-user=1)
#   all     every program except loginwindow and SecurityAgent; same, and wires a quarter of the memory for them
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
say() { echo "  $*"; }
die() { echo "STOP $*" >&2; exit 1; }
PAYLOAD=""; SYS=""; DATA=""; MODE=""; PASS=()
APPLE=""                               # the Apple-path installer; beside this package unless a test names a stand-in
MEMBYTES=""                            # hw.memsize; a test names its own
while [ $# -gt 0 ]; do case "$1" in
  --payload) PAYLOAD=${2:-}; shift;; --system) SYS=${2:-}; shift;; --data) DATA=${2:-}; shift;; --esp) PASS+=(--esp "${2:-}"); shift;;
  --dry-run|--apply|--uninstall) MODE=$1;; --kdk|--kdk-keep) PASS+=("$1" "${2:-}"); shift;;
  # test-hook-begin
  --apple-installer) APPLE=${2:-}; shift;;
  --memsize) MEMBYTES=${2:-}; shift;;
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
APPS=${GG_ARCXE_APPS:-none}
case "$APPS" in none|chrome|all) ;; *) die "GG_ARCXE_APPS is none, chrome or all, not '$APPS'. Nothing was changed";; esac
# Files root must own are given to root only when this runs as root: Golden Gate always does, a test does not.
own() { [ "$(id -u)" = 0 ] || return 0; chown "$@"; }

GB="$DATA/Library/GPUBundles"; ST="$DATA/Library/ArcXe"; FW="$ST/firmware"
LIST="$GB/ArcXeMTLDriver.allow"; BUN="$GB/ArcXeMTLDriver.bundle"
MARK="$DATA/Library/NullMoth/arcxe"    # says this Mac was set up with this package (the start report and a later renewal read it)

if [ "$MODE" = --uninstall ]; then
  echo "STEP removing the Arc driver from macOS 27"
  # removed as links, never followed: a link left in these names by another install is taken away, not entered
  rm -rf "$BUN" "$BUN.new" "$LIST" "$GB/ArcXeVideo.off" "$FW" "$ST/config" "$ST/desktop-guard" "$ST/trace.log" "$MARK"
  rmdir "$ST" 2>/dev/null || true
  [ -f "$APPLE" ] || die "the Apple-path installer is not beside this package; the kernel drivers were left in place"
  exec /bin/bash "$APPLE" --payload "${APPLE%/*}" "${AVOL[@]}" ${PASS[@]+"${PASS[@]}"} --uninstall
fi

echo "STEP checking the Arc package"
MAN="$PAYLOAD/MANIFEST"; [ -f "$MAN" ] || die "the package has no MANIFEST. Nothing was changed"
n=0
while read -r kind mode sum path; do
  case "$kind" in F) ;; *) continue;; esac
  [ "$(md5 -q "$P$path" 2>/dev/null)" = "$sum" ] || die "$path does not match the package's MANIFEST. Nothing was changed"
  n=$((n + 1))
done < "$MAN"
[ "$n" -gt 0 ] || die "the package's MANIFEST lists no file. Nothing was changed"
say "$n package files match MANIFEST"
MB="$P/Library/GPUBundles/ArcXeMTLDriver.bundle"; GUC="$P/Library/ArcXe/firmware/i915/dg2_guc_70.bin"
for f in "$P/Library/Extensions/ArcXe.kext/Contents/Info.plist" "$P/Library/Extensions/ArcXe.kext/Contents/MacOS/ArcXe" \
  "$P/Library/Extensions/ArcXeFB.kext/Contents/Info.plist" "$P/Library/Extensions/ArcXeFB.kext/Contents/MacOS/ArcXeFB" \
  "$MB/Contents/Info.plist" "$MB/Contents/MacOS/ArcXeMTLDriver" "$MB/Contents/Resources/libarcxe_metal.dylib" \
  "$MB/Contents/Resources/libvulkan_intel.dylib" "$MB/Contents/Resources/libnvmtl_translate.dylib" "$GUC"; do
  [ -e "$f" ] || die "the package lacks ${f#$P}. Nothing was changed"
done
# The two kernel drivers must be the ones the Metal driver and the Apple-path installer expect, by identifier.
for k in ArcXe ArcXeFB; do
  id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$P/Library/Extensions/$k.kext/Contents/Info.plist" 2>/dev/null)
  [ "$id" = "com.arcxe.driver.$k" ] || die "$k.kext names '$id', not com.arcxe.driver.$k. Nothing was changed"
done
# The Metal driver is loaded by WindowServer, which is killed for a bundle whose seal does not hold.
/usr/bin/codesign --verify --strict "$MB" >/dev/null 2>&1 || die "the Metal driver's seal does not hold. Nothing was changed"
# Intel's GuC firmware (the card's own scheduler): the check of fw_fetch.sh of the ArcXe release, over the CSS header
# (little-endian dwords: [1] header size, [6] total size, [7] key size, [8] modulus, [9] exponent, [16] version)
dw() { od -An -tu4 -j$(( $1 * 4 )) -N4 "$GUC" | tr -d ' '; }
fsz=$(stat -f %z "$GUC" 2>/dev/null) || fsz=0
[ "$fsz" -ge 128 ] && [ "$fsz" -le 16777216 ] || die "the card's firmware has an implausible size ($fsz). Nothing was changed"
HDR=$(dw 1); TOT=$(dw 6); KEY=$(dw 7); MOD=$(dw 8); EXP=$(dw 9); VER=$(dw 16)
[ $(( (HDR - KEY - MOD - EXP) * 4 )) -eq 128 ] && [ "$TOT" -ge "$HDR" ] && [ "$fsz" -ge $(( 128 + (TOT - HDR) * 4 + KEY * 4 )) ] \
  || die "the card's firmware is not a whole firmware image. Nothing was changed"
FMAJ=$(( (VER >> 16) & 255 )); FMIN=$(( (VER >> 8) & 255 )); FPAT=$(( VER & 255 ))
[ "$FMAJ" -eq 70 ] && [ $(( FMIN * 256 + FPAT )) -ge $(( 29 * 256 + 2 )) ] \
  || die "the card's firmware is GuC $FMAJ.$FMIN.$FPAT; the driver speaks the interface of 70.29.2 and newer. Nothing was changed"
say "GuC firmware $FMAJ.$FMIN.$FPAT, $fsz bytes"
[ -f "$APPLE" ] || die "the Apple-path installer is not beside this package (${APPLE}); it links the card's kernel drivers. Nothing was changed"
# the folders the files go into must be real folders of the volume, not links someone left
for d in "$GB" "$ST" "$DATA/Library/NullMoth"; do
  [ ! -L "$d" ] || die "${d#$DATA} is a link. Nothing was changed"
done

echo "STEP the card's kernel drivers"
/bin/bash "$APPLE" --payload "${APPLE%/*}" "${AVOL[@]}" ${PASS[@]+"${PASS[@]}"} \
  --kit-kexts "$P/Library/Extensions" "$MODE" || die "the kernel drivers were not set up, so nothing else of the Arc driver was placed"
if [ "$MODE" = --dry-run ]; then
  say "would place: the Metal driver, the card's firmware, the driver's settings (programs on the card: $APPS), the marker"
  echo "OK   dry run: nothing was changed"; exit 0
fi

# From here the card's kernel drivers are in the auxiliary collection, and the next start of macOS 27 loads them. A stop
# says so, so that the install is finished or taken away before that start.
die() { echo "STOP $*. The card's kernel drivers are already linked for macOS 27: run this install again, or remove it, before starting macOS 27" >&2; exit 1; }

echo "STEP placing the Metal driver, the firmware and the settings"
mkdir -p "$GB" "$ST" "${MARK%/*}" || die "could not make the folders"
[ ! -L "$GB" ] && [ ! -L "$ST" ] && [ ! -L "${MARK%/*}" ] || die "a folder of the driver became a link while it was being set up"
# The bundle may be mapped into running processes where this runs on macOS 27 itself: it is never written over; the new
# one is made beside it and the two are swapped by renaming. A link at the old name (an earlier install that put the
# bundle elsewhere) is taken away as a link.
[ -L "$BUN" ] && { rm -f "$BUN" || die "could not remove the link $BUN"; }
rm -rf "$BUN.new" && /usr/bin/ditto "$MB" "$BUN.new" || die "could not copy the Metal driver"
own -R root:wheel "$BUN.new"
# (WindowServer is not root: a bundle it cannot read is "Cannot find executable for CFBundle" and nothing else)
chmod -R u+rwX,go+rX,go-w "$BUN.new" || die "could not set the Metal driver's modes"
/usr/bin/codesign --verify --strict "$BUN.new" >/dev/null 2>&1 || die "the copied Metal driver's seal does not hold"
rm -rf "$BUN.old" && { [ ! -e "$BUN" ] || mv "$BUN" "$BUN.old"; } && mv "$BUN.new" "$BUN" || die "could not put the Metal driver in place"
rm -rf "$BUN.old"
# launchd and WindowServer refuse a program that still carries the quarantine flag of a download
xattr -dr com.apple.quarantine "$BUN" 2>/dev/null || true
say "Metal driver placed"
# The bundle's video part (VideoToolbox decoder and encoder, FFmpeg) registers in every program the driver gives a device
# to, through an interface read off macOS 26's VideoToolbox: switched off for the machine until it has run on macOS 27,
# before the settings that turn the card on are written.
: > "$GB/ArcXeVideo.off" && chmod 644 "$GB/ArcXeVideo.off" || die "could not write the video switch"; own root:wheel "$GB/ArcXeVideo.off"

# firmware: the kext refuses a file that is not root's or that others may write
rm -rf "$FW.new" && mkdir -p "$FW.new/i915" && cp "$GUC" "$FW.new/i915/dg2_guc_70.bin" || die "could not copy the firmware"
rm -rf "$FW" && mv "$FW.new" "$FW" || die "could not put the firmware in place"
own -R root:wheel "$FW"; chmod -R go-w,a+rX "$FW"
own root:wheel "$ST"; chmod 755 "$ST"

# The settings the driver reads at every start (ArcXe README, "Install"): bring the card up at every boot and offer
# WindowServer the device and the display pipe. Written new each time, as the community installer does.
SYSMEM=$(( ${MEMBYTES:-$(sysctl -n hw.memsize 2>/dev/null || echo 0)} / 4 / 1048576 ))
[ "$SYSMEM" -ge 1024 ] || SYSMEM=1024; [ "$SYSMEM" -le 16384 ] || SYSMEM=16384
{ printf 'level=8\nauto=1\ndesktop=1\nboot-settle-ms=2000\n'
  [ "$APPS" = none ] || printf 'client-any-user=1\n'
  [ "$APPS" != all ] || printf 'client-sysmem-mb=%d\n' "$SYSMEM"; } > "$ST/config.new" && mv "$ST/config.new" "$ST/config" || die "could not write the driver's settings"
own root:wheel "$ST/config"; chmod 644 "$ST/config"
# the list of programs that get a Metal device (beside the bundle, which a sandboxed program may read; /Library/ArcXe it may not)
HEAD1='# processes that may have a Metal device from ArcXeMTLDriver.bundle, one name per line; a line that ends in * is a prefix'
case "$APPS" in
  none)   rm -f "$LIST";;
  chrome) printf '%s\n' "$HEAD1" 'Google Chrome Helper*' > "$LIST.new" && mv "$LIST.new" "$LIST";;
  all)    printf '%s\n' "$HEAD1" '# a star alone: every program. A line that begins with ! takes a program off again, whatever else names it' \
            'Google Chrome Helper*' '*' '!loginwindow' '!SecurityAgent' > "$LIST.new" && mv "$LIST.new" "$LIST";;
esac || die "could not write the list of programs"
[ "$APPS" = none ] || { own root:wheel "$LIST"; chmod 644 "$LIST"; }
# a fresh install starts with the boot guard closed (an attempt the trace left open is closed) and the display guard clear
if [ -f "$ST/trace.log" ]; then echo "== end (reset by install $(date +%Y-%m-%dT%H:%M:%S))" >> "$ST/trace.log"; fi
rm -f "$ST/desktop-guard"
: > "$MARK" && chmod 644 "$MARK" || die "could not write the marker"; own root:wheel "$MARK"
say "installed (programs on the card: $APPS); restart into macOS 27 to finish"
echo "OK   the Arc driver is set up"
