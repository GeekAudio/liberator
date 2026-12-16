#!/bin/bash
# install-apple.sh - macOS 27.2 on a real Intel Mac (2013 and later), run from Tahoe on the same Mac (Golden Gate's
# finish step does that). macOS 27 for Intel has no graphics drivers; this Mac's Tahoe has the ones it runs on. This
# package works the same way on every Mac:
#  1. reads which graphics drivers the running Tahoe has loaded (AMD, Intel or NVIDIA), copies those kernel drivers
#     into a private folder and the same vendors' user-space bundles onto the macOS 27 system volume. They are read
#     from this Mac and never shipped.
#  2. on AMD graphics, adds one load command to macOS 27's copy of libAMDIL902 (Tahoe's shader compiler) so it loads
#     amdil_rtfix.dylib, which lets it compile macOS 27's shaders. Only the exact 18,187,216-byte build is changed.
#  3. links the auxiliary kernel collection (those graphics drivers + NMXAudio, the audio driver) against the laid-down
#     macOS 27.2 boot and system collections. kmutil must run here: macOS 27's own refuses this pair.
#  4. installs three helpers on macOS 27: RenderBox on its CPU renderer (this GPU has no framebuffer fetch), the
#     internal speakers as the default output, and a DHCP request for wired ports that come up without an address.
#
#   sudo bash install-apple.sh --payload <this folder> --system "/Volumes/<name>" --data "/Volumes/<name> - Data"
#        [--esp <partition>] [--kdk <folder or .dmg>] [--kdk-keep <folder>] [--dry-run | --apply | --uninstall]
#
# Intel graphics: Tahoe keeps the code of Apple's Intel graphics drivers only inside its kernel collection - the
# driver folders in /System/Library/Extensions hold an Info.plist and no program, and a folder like that links to
# nothing. For those drivers the code is taken from Apple's Kernel Debug Kit for this Mac's own Tahoe build, which
# holds the same drivers (same version) as files: an installed kit (/Library/Developer/KDKs), one given with --kdk, or
# the kit's disk image, downloaded once (about 1.2 GB) and accepted only when its package is signed by Apple.
#
# No mode word is a dry run. Code 0 done or clean dry run, 1 refused or failed, 2 unknown option, 3 a dry run whose
# drivers do not link against the macOS 27.2 collections (the caller can choose another graphics package).
# A file it adds is listed in added.list under <data>/Library/NullMoth/golden-gate/apple; a file it replaces is kept
# first under .../apple/orig/<path>. --uninstall removes the added files and puts the kept ones back.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
HERE=$(cd "$(dirname "$0")" && pwd)
PAYLOAD=$HERE; SYS=""; DATA=""; MODE="--dry-run"; KDK=""
KDK_KEEP=""                            # where a dry run keeps a downloaded Debug Kit image (the caller's private folder)
KDK_URL_BASE="https://github.com/dortania/KdkSupportPkg/releases/download"   # <build>/Kernel_Debug_Kit_<version>_build_<build>.dmg
KDK_NEED_GB=9                          # chosen: the image (1.2 GB) plus its opened package (5.5 GB) plus room to work
TBUILD=""; TVER=""                     # this Tahoe's build and version (read below when a kit is needed)
KDK_INSTALLED=/Library/Developer/KDKs  # where installed kits live
PKGUTIL=/usr/sbin/pkgutil; HDIUTIL=/usr/bin/hdiutil; CURL=/usr/bin/curl; CODESIGN=/usr/bin/codesign
# test-hook-begin
KMUTIL=/usr/bin/kmutil
TROOT=""; TDATA=""; TCRYPT=""            # this Mac's Tahoe when it is not the running system (see below)
TAHOE_EXT=""                           # one folder holding Tahoe's AMD drivers and bundles, in place of the search
MODEL=""                               # the Mac's model, in place of reading it
GFXIDS=""                              # graphics driver bundle IDs, in place of reading what Tahoe has loaded
KITKEXTS=""                            # --kit-kexts: a folder of kexts the kit itself carries for this card
KITIDS=""                              # their bundle IDs: the card's driver, so each must end up in the collection
# test-hook-end
while [ $# -gt 0 ]; do case "$1" in
  --payload) PAYLOAD=${2:-}; shift;; --system) SYS=${2:-}; shift;; --data) DATA=${2:-}; shift;; --esp) shift;;
  --dry-run|--apply|--uninstall) MODE=$1;; --kdk) KDK=${2:-}; shift;; --kdk-keep) KDK_KEEP=${2:-}; shift;;
  --kit-kexts) KITKEXTS=${2:-}; shift;;
  # test-hook-begin
  --kmutil) KMUTIL=${2:-}; shift;; --tahoe-ext) TAHOE_EXT=${2:-}; shift;; --tahoe-root) TROOT=${2:-}; shift;; --model) MODEL=${2:-}; shift;; --gfx-ids) GFXIDS=${2:-}; shift;;
  --tahoe-build) TBUILD=${2:-}; shift;; --tahoe-version) TVER=${2:-}; shift;; --kdk-installed) KDK_INSTALLED=${2:-}; shift;;
  --pkgutil) PKGUTIL=${2:-}; shift;; --hdiutil) HDIUTIL=${2:-}; shift;; --curl) CURL=${2:-}; shift;; --codesign) CODESIGN=${2:-}; shift;;
  # test-hook-end
  *) echo "STOP unknown option $1"; exit 2;; esac; shift; done
# >>> common.sh kitsay
say() { echo "  $*"; }
die() { echo "STOP $*"; exit 1; }
# <<< common.sh kitsay
# >>> common.sh kcset
# The auxiliary kernel collection is ONE file shared by every NullMoth package (driver, igpu, apple). A package that links
# it from only its own extensions drops the ones an earlier package placed there, so each links the union. Before it
# writes anything it also refuses a union in which two different bundles define the same OSMetaClass: kmutil links such a
# collection without complaint and the kernel refuses it at start.
KC_NM=${KC_NM:-/usr/bin/nm}
KC_PB=/usr/libexec/PlistBuddy
kc_bundle_id() { "$KC_PB" -c 'Print :CFBundleIdentifier' "$1/Contents/Info.plist" 2>/dev/null; }
# kc_installed_kexts <data volume, or empty for the running system> <this package: driver|igpu|apple>: the extensions the
# OTHER packages placed in /Library/Extensions and that are still there, one folder per line
kc_installed_kexts() {
  local d=${1%/} me=$2 n st k
  for n in driver igpu apple; do
    [ "$n" = "$me" ] && continue
    st="$d/Library/NullMoth/golden-gate/$n/added.list"; [ -f "$st" ] || continue
    sed -E -n 's#^(D:)?(/Library/Extensions/[^/]+\.kext)(/.*)?$#\2#p' "$st"
  done | sort -u | while IFS= read -r k; do [ -d "$d$k" ] && printf '%s\n' "$d$k"; done
  return 0
}
# kc_classes <extension folder>: the OSMetaClass names its executable defines (the __ZN<n><Name>10gMetaClassE symbols)
kc_classes() {
  local exe
  exe=$("$KC_PB" -c 'Print :CFBundleExecutable' "$1/Contents/Info.plist" 2>/dev/null) || return 0
  [ -f "$1/Contents/MacOS/$exe" ] || return 0
  { "$KC_NM" -gU -arch x86_64 "$1/Contents/MacOS/$exe" 2>/dev/null || "$KC_NM" -gU "$1/Contents/MacOS/$exe" 2>/dev/null; } \
    | sed -E -n 's/^.* [A-Za-z] __ZN[0-9]+(.*)10gMetaClassE$/\1/p' | sort -u
}
# kc_clash_gate: extension folders on stdin, one per line. Prints one line per class that two different bundle ids define
# and returns 1; the same bundle id twice (one extension in two places) is not a clash.
kc_clash_gate() {
  local k id c
  while IFS= read -r k; do
    [ -d "$k" ] || continue; id=$(kc_bundle_id "$k"); [ -n "$id" ] || continue
    kc_classes "$k" | while IFS= read -r c; do printf '%s\t%s\t%s\n' "$c" "$id" "${k##*/}"; done
  done | sort -u | awk -F'\t' '{ if (($1 in id) && id[$1] != $2) { print nm[$1] " (" id[$1] ") and " $3 " (" $2 ") both define the class " $1; bad = 1 } else { id[$1] = $2; nm[$1] = $3 } } END { exit bad }'
}
# <<< common.sh kcset

[ -n "$SYS" ] && [ -d "$SYS/System/Library" ] || die "--system must name the mounted macOS 27 system volume"
[ -n "$DATA" ] && [ -d "$DATA" ] || die "--data must name the mounted macOS 27 data volume"
# Run from Tahoe (Golden Gate's finish step) Tahoe is the running system. Run on macOS 27 itself (the local step: a
# newer kit or a repair) it is not, and reading the running system would read macOS 27's drivers, version and shared
# cache in place of Tahoe's. So on macOS 27 this Mac's Tahoe volumes are found (the System-role APFS volume whose
# version is 26), mounted read-only if they are not mounted, and every Tahoe source is read from them: its drivers
# (system volume, and /Library/Extensions on its data volume), its version and build, its Debug Kits, and its shared
# cache (the OS cryptex image in Preboot/<volume group>/cryptex1/current/os.dmg, attached read-only).
mnt_of() { diskutil info "$1" 2>/dev/null | sed -n 's/^ *Mount Point: *//p'; }
mount_ro() { local m; m=$(mnt_of "$1"); case "$m" in ""|"Not Mounted") diskutil mount readOnly "$1" >/dev/null 2>&1; m=$(mnt_of "$1");; esac
  case "$m" in ""|"Not Mounted") return 1;; esac; echo "$m"; }
if [ "$MODE" != --uninstall ] && [ -z "$TROOT" ] && [ -z "$TAHOE_EXT" ] && [ "$(cd "$SYS" 2>/dev/null && pwd -P)" = / ]; then
  for dev in $(diskutil apfs list 2>/dev/null | sed -n 's/.*APFS Volume Disk (Role): *\(disk[0-9s]*\) (System).*/\1/p'); do
    m=$(mount_ro "$dev") || continue; [ "$m" = / ] && continue
    case "$(/usr/libexec/PlistBuddy -c 'Print :ProductVersion' "$m/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)" in
      26.*) TROOT=$m; TGROUP=$(diskutil info "$dev" | sed -n 's/^ *APFS Volume Group: *//p'); break;; esac
  done
  [ -n "$TROOT" ] || die "this Mac's Tahoe (macOS 26) system volume was not found; the drivers are carried from it. Nothing was changed"
  # The data volume's UUID is the volume group's. A locked (FileVault) data volume only costs root-patched drivers
  # in its /Library/Extensions and installed Debug Kits; the Debug Kit is then downloaded.
  [ -n "$TGROUP" ] && TDATA=$(mount_ro "$TGROUP") || say "note: Tahoe's data volume could not be opened; its /Library/Extensions is not searched"
  img="/System/Volumes/Preboot/$TGROUP/cryptex1/current/os.dmg"
  if [ -n "$TGROUP" ] && [ -f "$img" ]; then
    TCRYPT=$(hdiutil info 2>/dev/null | awk -v p="$img" '$1 == "image-path" { on = ($3 == p) } on && /^\/dev\// { n = split($0, f, "\t"); if (f[n] ~ /^\//) { print f[n]; exit } }')
    [ -n "$TCRYPT" ] || TCRYPT=$(hdiutil attach -readonly -nobrowse -noverify -noautoopen "$img" 2>/dev/null | awk -F'\t' '$NF ~ /^\// { m = $NF } END { print m }')
    # macOS 27.2's hdiutil refuses this image ("attach failed - Invalid argument"); diskutil's own attach mounts it
    [ -n "$TCRYPT" ] || TCRYPT=$(diskutil image attach --readOnly --mountOptions nobrowse "$img" 2>/dev/null | awk -F'\t' '$NF ~ /^\// { m = $NF } END { print m }')
  fi
  say "this Mac's Tahoe is read from $TROOT${TDATA:+ and $TDATA}${TCRYPT:+ (shared cache in $TCRYPT)}"
fi
if [ -n "$TROOT" ]; then
  [ -n "$TVER" ] || TVER=$(/usr/libexec/PlistBuddy -c 'Print :ProductVersion' "$TROOT/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)
  [ -n "$TBUILD" ] || TBUILD=$(/usr/libexec/PlistBuddy -c 'Print :ProductBuildVersion' "$TROOT/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)
  [ "$KDK_INSTALLED" = /Library/Developer/KDKs ] && [ -n "$TDATA" ] && KDK_INSTALLED="$TDATA/Library/Developer/KDKs"
  # macOS 27 cannot build an Intel kernel collection: its kmutil is Apple-silicon only, and the collection
  #   builder in its Intel library cache has dropped x86_64 too ("unsupported arch: x86_64 / Unsupported
  #   collection kind"). A run from 27 itself therefore links with Tahoe's own parts: the Intel slice of
  #   Tahoe's kmutil (a universal one is started as arm64e on 27), pointed at Tahoe's collection builder taken
  #   out of Tahoe's shared cache (dyld would take 27's cached copy by its usual name).
  if [ "$KMUTIL" = /usr/bin/kmutil ] && [ -x "$TROOT/usr/bin/kmutil" ] && [ "$(cd "$SYS" && pwd -P)" = / ]; then
    TCACHE=""
    for c in ${TCRYPT:+"$TCRYPT/System/Library/dyld/dyld_shared_cache_x86_64"} "$TROOT/System/Library/dyld/dyld_shared_cache_x86_64"; do
      [ -f "$c" ] && { TCACHE=$c; break; }
    done
    [ -n "$TCACHE" ] || die "this Mac's Tahoe has no Intel shared cache to take the collection builder from. Nothing was changed"
    # a short folder name: the builder's new name must fit where the old one was
    KTOOLS=$(mktemp -d /var/tmp/ggk.XXXXXX) || die "no private folder for the link tools"
    trap 'rm -rf "$KTOOLS"' EXIT
    "$PAYLOAD/ggmacho" rebuild "$TCACHE" /usr/lib/libKernelCollectionBuilder.dylib "$KTOOLS/kcb.dylib" >/dev/null \
      && "$PAYLOAD/ggmacho" relink "$TROOT/usr/bin/kmutil" "$KTOOLS/kmutil" /usr/lib/libKernelCollectionBuilder.dylib "$KTOOLS/kcb.dylib" >/dev/null \
      || die "could not prepare Tahoe's kmutil to link from macOS 27. Nothing was changed"
    chmod 755 "$KTOOLS/kmutil"
    /usr/bin/codesign -d --entitlements - --xml "$TROOT/usr/bin/kmutil" > "$KTOOLS/ents.plist" 2>/dev/null
    EARGS=(); [ -s "$KTOOLS/ents.plist" ] && EARGS=(--entitlements "$KTOOLS/ents.plist")
    /usr/bin/codesign -f -s - "$KTOOLS/kcb.dylib" >/dev/null 2>&1 \
      && /usr/bin/codesign -f -s - ${EARGS[@]+"${EARGS[@]}"} "$KTOOLS/kmutil" >/dev/null 2>&1 \
      || die "could not sign the link tools. Nothing was changed"
    "$KTOOLS/kmutil" inspect -a x86_64 -V release -B "$SYS/System/Library/KernelCollections/BootKernelExtensions.kc" >/dev/null 2>&1 \
      || die "Tahoe's kmutil does not run on this macOS 27. Nothing was changed"
    KMUTIL="$KTOOLS/kmutil"
    say "drivers are linked with Tahoe's kmutil (macOS 27's builds for Apple silicon only)"
  fi
fi
STATE="$DATA/Library/NullMoth/golden-gate/apple"; ADDED="$STATE/added.list"; KEPT="$STATE/orig"
# The collection loader and its launch job come from the NVIDIA package, which sits beside this one in the kit. A dry
# run says so and goes on; an install stops, because drivers with nothing to load them are worse than none.
AUXJOB="$PAYLOAD/../driver/auxkcload-job.sh"
AUX_HELPERS=0
[ -f "$AUXJOB" ] && { . "$AUXJOB" && AUX_HELPERS=1; }
AUX="$DATA/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
BOOTKC="$SYS/System/Library/KernelCollections/BootKernelExtensions.kc"
SYSKC="$SYS/System/Library/KernelCollections/SystemKernelExtensions.kc"
KERNEL="$SYS/System/Library/Kernels/kernel"
P="$PAYLOAD/payload"; MAN="$PAYLOAD/MANIFEST"
IL=System/Library/Extensions/AMDShared.bundle/Contents/PlugIns/libAMDIL902.dylib
IL_SIZE=18187216
HOOK=/Library/NullMoth/lib/amdil_rtfix.dylib
# The Metal driver for this card family. Its Tahoe copy (with the legacy Metal support a root patch adds) is the only
# build the two drawing helpers below were measured with.
BRONZE=AMDMTLBronzeDriver.bundle; BRONZE_SIZE=4092848
ONEQ=/Library/NullMoth/lib/amd_onequeue.dylib; RBD=/Library/NullMoth/lib/rbdest.dylib
# These three load into the window server and every Metal program, so they live where only root can write. They were
# in /usr/local/lib/nullmoth, which Intel Homebrew (and the apps' own Homebrew set-up) gives to the user: replacing one
# ran that user's code inside the window server. A kit payload made before this keeps them at the old place; they are
# read from there and installed here (psrc), and the old copies are removed.
OLDLIB=/usr/local/lib/nullmoth
psrc() { if [ -f "$P$1" ]; then printf '%s' "$P$1"; else printf '%s' "$P$OLDLIB/${1##*/}"; fi; }

rel() { case "$1" in "$SYS"/*) echo "S:${1#"$SYS"}";; *) echo "D:${1#"$DATA"}";; esac; }
abs() { case "$1" in S:*) echo "$SYS${1#S:}";; D:*) echo "$DATA${1#D:}";; esac; }

if [ "$MODE" = --uninstall ]; then
  echo "STEP removing the Mac Pro package"
  [ -f "$ADDED" ] || { say "nothing was installed by this package"; exit 0; }
  # The system volume is mounted read-only after a restart, exactly as for an install: make it writable first. Without
  # this every removal and every put-back on it failed, and the backup was then deleted anyway.
  if mount | grep -F " on $SYS (" | grep -q 'read-only'; then
    /sbin/mount -uw "$SYS" 2>/dev/null
    mount | grep -F " on $SYS (" | grep -q 'read-only' && die "the macOS 27 system volume is read-only and could not be made writable. Nothing was changed"
  fi
  while IFS= read -r r; do [ -n "$r" ] && rm -rf "$(abs "$r")"; done < "$ADDED"
  bad=0
  if [ -d "$KEPT" ]; then
    while IFS= read -r f; do f=${f#./}; t=$(abs "${f%%/*}:/${f#*/}")
      { mkdir -p "${t%/*}" && cp -pR "$KEPT/$f" "$t"; } || { say "could not put back $t"; bad=1; }
    done < <(cd "$KEPT" && find . -type f -o -type l)
  fi
  # The kept originals are the only copy: they are deleted only when every one of them went back.
  [ "$bad" = 0 ] || die "some files could not be put back; the originals are still kept in $KEPT"
  OTHERS=$(kc_installed_kexts "$DATA" apple)
  [ -z "$OTHERS" ] || say "NOTE the collection in place is the one from before this package; the extensions of the other packages ($(printf '%s' "$OTHERS" | tr '\n' ' ')) may be missing from it. Install one of those packages again to rebuild it"
  rm -rf "$STATE"; say "removed; restart to finish"; exit 0
fi

echo "STEP checking this Mac and the package"
# Golden Gate says whether the startup files are a real Mac's own (GG_EFIKIND=mac); a PC on AMD graphics is not served
# by this package. --model stands in for a test.
GIVEN=$MODEL; [ -n "$MODEL" ] || MODEL=$(sysctl -n hw.model 2>/dev/null)
# A PC (GG_EFIKIND=pc) whose Tahoe runs its built-in graphics on Apple's driver gets that driver alone: the kit's own
# PC path already covers the rest of a PC, so nothing else of its Tahoe is carried, and the Mac-only helpers stay off.
PC=0
if [ "${GG_EFIKIND:-}" = pc ]; then PC=1; say "a PC: only the graphics drivers its Tahoe runs on are carried"
elif [ "${GG_EFIKIND:-}" != mac ] && [ -z "$GIVEN" ]; then
  die "this package is for real Macs and PCs on Apple's graphics driver, and Golden Gate did not say which this is. Nothing was changed"; fi
[ $PC = 1 ] || case "$MODEL" in *Mac*) say "a real Mac: $MODEL";; *) die "this package is for real Macs; this machine reads as '$MODEL'. Nothing was changed";; esac
# Model class: what sits behind the keyboard, trackpad and audio (see MODELS.md), reported so a log shows it.
# The model comes from the firmware's own board data first: a boot loader may show another model name to macOS.
T2=0; SPI=0; REAL=$MODEL
if [ -z "$GIVEN" ]; then
  b=$(ioreg -rd1 -c IOPlatformExpertDevice 2>/dev/null | sed -n 's/.*"target-type" = <"\([^"]*\)">.*/\1/p;s/.*"board-id" = <"\([^"]*\)">.*/\1/p' | head -1)
  [ -n "$b" ] && say "board data: $b"
fi
case "$MODEL" in
  MacBookAir8,*|MacBookAir9,*|MacBookPro15,*|MacBookPro16,*|Macmini8,*|iMac20,*|iMacPro1,1|MacPro7,1) T2=1;;
  MacBook8,1|MacBook9,1|MacBook10,1|MacBookPro12,1|MacBookPro13,*|MacBookPro14,*) SPI=1;;
esac
if [ "$GIVEN" = "" ] && [ "$T2" = 0 ]; then   # a spoofed model name must not hide a T2: look for its bridge on the PCI bus
  ioreg -rxc IOPCIDevice 2>/dev/null | grep -qiE '"vendor-id" = <6b100000>' &&
    ioreg -rxc IOPCIDevice 2>/dev/null | grep -qiE '"device-id" = <(01|02|03)180000>' && T2=1
fi
# T1 and T2 Macs are not refused: their own Tahoe already runs the drivers for what sits behind the T1/T2 chip or the SPI
# bus (Apple's own on a Tahoe-supported Mac, the patcher's on an older one), and those are carried over below like every
# other driver. Said here so a report shows which class the Mac is in.
[ "$T2" = 1 ] && say "$REAL has an Apple T2 chip: its storage, keyboard, trackpad and speaker drivers come from its own Tahoe"
[ "$SPI" = 1 ] && say "$REAL has its keyboard and trackpad on an SPI bus: those drivers come from its own Tahoe"
# MAC-M4: the 2016-2017 models use a CS8409 codec with amplifiers, which no driver in this package covers (NMXAudio has
# quirk rows for the 2012-2015 CS4206/CS4208 Macs). Said before anything is changed so the user is not surprised at first boot.
case "$MODEL" in MacBookPro13,*|MacBookPro14,*|MacBook9,1|MacBook10,1)
  say "NOTE $REAL: there is no driver for its internal speakers in macOS 27 (CS8409 with amplifiers); use USB or Bluetooth audio";; esac
[ -f "$MAN" ] || die "the package has no MANIFEST. Nothing was changed"
# What the Mac itself reports about the parts the model lists cannot settle (which graphics chips and which one drives the
# panel, the audio codec's subsystem id, whether the internal SSD is visible and behind what). Saved on a real Mac before
# anything is linked, so a field report carries the data the next fix needs. Read-only; bounded; the support-log collector reads it.
if [ "$MODE" = --apply ] && { [ -z "$GIVEN" ] || [ -n "${GG_HWFACTS_FORCE:-}" ]; }; then
  HWIOREG=${GG_IOREG:-/usr/sbin/ioreg}; HWDISKUTIL=${GG_DISKUTIL:-/usr/sbin/diskutil}
  HWF="$DATA/Library/NullMoth/golden-gate/apple-hardware-facts.log"
  if mkdir -p "$(dirname "$HWF")" 2>/dev/null; then
    { echo "== $(date '+%Y-%m-%d %H:%M:%S') $REAL T2=$T2 SPI=$SPI"
      echo "-- PCI devices: name, vendor, device, subsystem, class"
      "$HWIOREG" -rxc IOPCIDevice 2>/dev/null | grep -E '^ *\+-o |"(vendor-id|device-id|subsystem-vendor-id|subsystem-id|class-code)" =' | head -n 400
      echo "-- Wi-Fi: the controller macOS publishes (none means no driver attached to the card)"
      "$HWIOREG" -rxc IO80211Controller 2>/dev/null | grep -E '^ *\+-o ' | head -n 10
      echo "-- display and graphics: who owns the panel"
      "$HWIOREG" -rxc IOFramebuffer 2>/dev/null | grep -E '^ *\+-o |"(IOName|AAPL,boot-display|IOFBCurrentPixelCount)"' | head -n 80
      "$HWIOREG" -rc IODisplayConnect 2>/dev/null | grep -E '^ *\+-o ' | head -n 20
      echo "-- audio: controller and codec ids"
      "$HWIOREG" -rxc AppleHDAController 2>/dev/null | grep -E '^ *\+-o |"(vendor-id|device-id|subsystem-id)" =' | head -n 40
      # -c matches subclasses too (the graphics object on a test PC is a subclass of IOFramebuffer); nothing greps a class name.
      # A Mac with no AppleHDA has no codec objects: the audio devices that are there are listed instead.
      hdac=$("$HWIOREG" -rxc IOHDACodecDevice 2>/dev/null | grep -E '^ *\+-o |"(IOHDACodecVendorID|IOHDACodecRevisionID|IOHDACodecAddress)"' | head -n 40)
      if [ -n "$hdac" ]; then printf '%s\n' "$hdac"
      else echo "(no HDA codec objects; audio devices instead)"; "$HWIOREG" -rxc IOAudioDevice 2>/dev/null | grep -E '^ *\+-o ' | head -n 20; fi
      echo "-- internal storage: controller and disks"
      "$HWIOREG" -rxc IONVMeController 2>/dev/null | grep -E '^ *\+-o |"(Model Number|Vendor Name|IOName)"' | head -n 40
      "$HWDISKUTIL" list internal 2>/dev/null | head -n 40
    } 2>/dev/null | sed -e "s#/Users/[^/ ]*#~#g" | head -c 60000 > "$HWF"
    say "this Mac's hardware facts are saved for the support log"
  fi
fi
# shellcheck disable=SC2034 # assigned on purpose (a read field that is skipped, or a value kept for the log)
while read -r kind mode sum path; do
  case "$kind" in F) [ "$(md5 -q "$P$path" 2>/dev/null)" = "$sum" ] || die "$path does not match the package's MANIFEST. Nothing was changed";; esac
done < <(grep -v '^#' "$MAN")
say "package files match MANIFEST"
# The whole Mac, the way the PC side maps a PC: every driver this Mac's Tahoe has loaded that macOS 27's own
# collections do not carry (graphics, Wi-Fi, Bluetooth, audio, USB, Thunderbolt, sensors) is carried over and linked
# for macOS 27. Apple's copies are in /System/Library/Extensions; a root patch may have put some in /Library/Extensions.
# A kext OpenCore injected has no folder on disk and is left out (OpenCore injects it into macOS 27 as well).
# DIRS is an array: Tahoe's volume is often named "Mac OS", and a space-joined list split "/Volumes/Mac OS/..." in two,
# so no kext was ever found there ("found no driver of this machine's Tahoe to carry over", Mac Pro on macOS 27).
# TAHOE_EXT (a test override) is still a space-separated list.
if [ -n "${TAHOE_EXT:-}" ]; then read -r -a DIRS <<< "$TAHOE_EXT"
elif [ -n "$TROOT" ]; then DIRS=("$TROOT/System/Library/Extensions"); [ -n "$TDATA" ] && DIRS+=("$TDATA/Library/Extensions")
else DIRS=(/System/Library/Extensions /Library/Extensions); fi
# The macOS 26 AMD GCN 1-3 set (1401's package/amdgcn: Apple's macOS 12 drivers, kexts renamed com.nullmoth.legacy.*) keeps
# its Metal, OpenGL and video bundles in Tahoe's /Library/GPUBundles, and its kexts name them there. TAHOE_GB is a test
# override.
if [ -n "${TAHOE_GB:-}" ]; then GBDIR=${TAHOE_GB:-}
elif [ -n "$TROOT" ]; then GBDIR=${TDATA:+$TDATA/Library/GPUBundles}
else GBDIR=/Library/GPUBundles; fi
for f in "$KERNEL" "$BOOTKC" "$SYSKC"; do [ -f "$f" ] || die "the macOS 27 volume has no ${f##*/}: lay down macOS 27 and its kernel collections first"; done
if [ -z "$GFXIDS" ]; then
  in27=$("$KMUTIL" inspect -B "$BOOTKC" -S "$SYSKC" 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i ~ /^com\./) print $i}' | sort -u)
  # What Tahoe had loaded is recorded at the finish step; on macOS 27 that record is used. A Mac installed before the
  # record existed falls back to what macOS 27 has loaded now (its earlier carried drivers among them).
  if [ -n "$TROOT" ] && [ -s "$DATA/Library/NullMoth/golden-gate/apple/tahoe-loaded.list" ]; then LOADED_SRC="$DATA/Library/NullMoth/golden-gate/apple/tahoe-loaded.list"
  else LOADED_SRC=""; [ -n "$TROOT" ] && say "note: no record of what Tahoe loaded; the drivers macOS 27 has loaded now are used"; fi
  GFXIDS=$({ if [ -n "$LOADED_SRC" ]; then cat "$LOADED_SRC"; else kmutil showloaded --list-only 2>/dev/null; fi; } | awk '{for(i=1;i<=NF;i++) if($i ~ /^com\./ || $i == "org.b00t0x.AppleIntelTGLCompat") print $i}' | sort -u |
    grep -vxF -f <(printf '%s\n' "$in27" com.nullmoth.NMXAudio) | grep -v '^com\.apple\.kpi\.' | tr '\n' ' ')
fi
# macOS 27 on Intel starts through the kit's own platform layer, which OpenCore injects: A2XACPIPlatform (the platform
# expert), NetArm2x86IOAPIC (the interrupt controller), AppleRTC, efiruntime, efinvram and smbios. Tahoe's Apple drivers
# for those same roles are never carried: linked beside the kit's, two drivers claim the platform expert, the interrupt
# controller and the timers, and macOS 27 froze at start with no panic and no network (Mac Pro 6,1). NullMoth's own
# drivers come from the kit, never from Tahoe: a test graphics driver loaded on Tahoe would claim the card.
PLATFORM_OWNED="com.apple.driver.AppleACPIPlatform com.apple.driver.AppleAPIC com.apple.driver.AppleHPET
 com.apple.driver.AppleRTC com.apple.driver.AppleEFIRuntime com.apple.driver.AppleSMBIOS com.apple.driver.AppleACPIEC
 com.apple.driver.AppleACPIButtons com.apple.driver.AppleLPC com.apple.driver.ApplePlatformEnabler
 com.apple.driver.AppleIntelMCEReporter com.apple.Dont_Steal_Mac_OS_X com.apple.driver.pmtelemetry"
kept=""; left=""
for id in $GFXIDS; do
  case " $(echo $PLATFORM_OWNED) " in *" $id "*) left="$left $id"; continue;; esac
  # Apple's own GCN code under the GCN set's renamed identifiers is carried like any Apple driver; NullMoth's own drivers
  # (the test graphics driver among them) still come from the kit only.
  case "$id" in com.nullmoth.legacy.*) kept="$kept $id"; continue;; com.nullmoth.*) left="$left $id"; continue;; esac
  kept="$kept $id"
done
GFXIDS=${kept# }
[ -n "$left" ] && say "left to the kit's own start-up drivers:$left"
# 1401's Kepler set (Apple's macOS 11 GeForce drivers, rebuilt on this Mac from Apple's own installer by 1401's older-card
# kit) is carried whether or not this Tahoe has loaded it: macOS 27's collection names each of its kexts. What is
# installed must be exactly what the kit built (its SHA256SUMS, kept by setup), so nothing else rides along with it.
KEPLER_IDS="com.apple.nvidia.NVDAStartup com.apple.nvidia.driver.NVDAResman com.apple.nvidia.driver.NVDAGK100Hal com.apple.GeForce"
if [ -n "$GBDIR" ] && [ -f "$GBDIR/GeForceKepler/libLLVM.dylib" ]; then
  KREDO="install them again from 1401 (Older graphics card drivers), restart macOS 26, then run Golden Gate again. Nothing was changed"
  if [ -n "${KEPLER_SET:-}" ]; then KSET=${KEPLER_SET:-}
  elif [ -n "$TROOT" ]; then KSET=${TDATA:+$TDATA/Library/NullMoth/gpukits/kepler-set}
  else KSET=/Library/NullMoth/gpukits/kepler-set; fi
  KLE=${DIRS[${#DIRS[@]}-1]}
  [ -n "$KSET" ] && grep -q ' Extensions/GeForce.kext/' "$KSET/SHA256SUMS" 2>/dev/null \
    || die "the Kepler drivers in macOS 26 have no record of what 1401 built (${KSET:-?}/SHA256SUMS): $KREDO"
  while read -r sum f; do
    case "$f" in GPUBundles/*) dst=$GBDIR/${f#GPUBundles/};; Extensions/*) dst=$KLE/${f#Extensions/};; *) die "the Kepler set's SHA256SUMS names $f: $KREDO";; esac
    [ "$(shasum -a 256 "$dst" 2>/dev/null | cut -d' ' -f1)" = "$sum" ] \
      || die "the Kepler drivers in macOS 26 differ from what 1401 built from Apple's installer ($f): $KREDO"
  done < "$KSET/SHA256SUMS"
  for id in $KEPLER_IDS; do case " $GFXIDS " in *" $id "*) ;; *) GFXIDS="${GFXIDS:+$GFXIDS }$id";; esac; done
  say "1401's Kepler set matches what its kit built from Apple's installer; its four kexts are carried"
fi
# Every kext in DIRS (top level and one plug-in level) read once as "bundle ID<tab>folder", in DIRS order. Looking each
# loaded ID up by reading every Info.plist again cost one PlistBuddy run per kext per ID: about 150,000 runs and over
# ten minutes on a Mac Pro. The first folder listed for an ID wins, as before.
KEXTINDEX=$(for d in "${DIRS[@]}"; do for k in "$d"/*.kext "$d"/*.kext/Contents/PlugIns/*.kext; do [ -d "$k" ] || continue
  i=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$k/Contents/Info.plist" 2>/dev/null) && [ -n "$i" ] && printf '%s\t%s\n' "$i" "$k"
done; done)
kext_of() {   # the folder of the kext with bundle ID $1
  local k; k=$(printf '%s\n' "$KEXTINDEX" 2>/dev/null | awk -F'\t' -v id="$1" '$1 == id { print $2; exit }'); [ -n "$k" ] && echo "$k"; }
# KEXTPATHS is one path per LINE: Apple's own kexts have spaces in their names ("Dont Steal Mac OS X.kext"), and a
# space-joined list split them ("could not copy Dont", Beta 4/5, real Macs).
NL='
'
VENDORS=""; KEXTPATHS=""; CARRY=""
# 1401's Intel HD 4000 / Haswell / Broadwell set (driver repo package/inteligpu: Apple's macOS 12 drivers, Apple's own
# identifiers) keeps its two kexts per generation in Tahoe's /Library/Extensions and its Metal, OpenGL and video bundles
# in /Library/GPUBundles. Its kexts are told apart from Tahoe's own Intel drivers, and from a root patch's copies in
# /System/Library/Extensions (which bring their bundles there, the AppleIntel vendor path below), by folder name and
# place. INTEL_ACCEL lists the set's accelerators that are carried.
INTEL_ACCEL=""; XE_ACCEL=0
intel_set_kext() {   # $1 = kext folder; 0 when it is one of the set's six kexts outside /System/Library/Extensions
  case "$1" in */System/Library/Extensions/*) return 1;; esac
  case "${1##*/}" in
    AppleIntelHD4000Graphics.kext|AppleIntelHD5000Graphics.kext|AppleIntelBDWGraphics.kext) INTEL_ACCEL="$INTEL_ACCEL ${1##*/}"; return 0;;
    AppleIntelFramebufferCapri.kext|AppleIntelFramebufferAzul.kext|AppleIntelBDWGraphicsFramebuffer.kext) return 0;;
    # b00t0x's WhateverXe Graphics package (Tiger Lake, Alder Lake, Raptor Lake): three kexts in /Library/Extensions whose
    # accelerator and framebuffer carry Apple's identifiers, and AppleIntelTGLCompat under its own (org.b00t0x...). Its
    # bundles are in /Library/GPUBundles, not in /System, and it needs nothing of Tahoe's /System AppleIntel*.bundle.
    AppleIntelTGLGraphics.kext) XE_ACCEL=1; return 0;;
    AppleIntelTGLGraphicsFramebuffer.kext|AppleIntelTGLCompat.kext) return 0;;
  esac
  return 1; }
is_gfx() { case "$1" in *Graphics*|*Framebuffer*|*TGLCompat*|*AMD*|*ATI*|*Radeon*|*Accelerat*|*GPU*|*Display*|*MCCS*|*nvidia*|*NVDA*|*GeForce*) return 0;; esac; return 1; }
# Which of those a picture actually depends on. The monitor-control and display-object drivers (MCCS, AppleDisplay)
# only carry brightness and DDC for an external screen, and a Debug Kit that does not hold one of them stopped the
# whole install on a Ryzen laptop (KDK 26.7.4 has no AppleMCCSControl). They are carried when they are there and left
# out when they are not; the drivers that draw are still a reason to stop.
gfx_essential() { case "$1" in *MCCS*|*AppleDisplay*) return 1;; esac; is_gfx "$1"; }
# Kexts the kit carries for a card that no driver of Tahoe's runs (the RX 9000 package gives its framebuffer and
# accelerator here). They are linked beside whatever Tahoe gives, and alone when Tahoe gives nothing.
if [ -n "$KITKEXTS" ]; then
  [ -d "$KITKEXTS" ] && [ ! -L "$KITKEXTS" ] || die "--kit-kexts must name a folder of the kit. Nothing was changed"
  for k in "$KITKEXTS"/*.kext; do [ -d "$k" ] && [ ! -L "$k" ] || continue
    id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$k/Contents/Info.plist" 2>/dev/null) && [ -n "$id" ] \
      || die "${k##*/} in the kit names no bundle identifier. Nothing was changed"
    KEXTPATHS="$KEXTPATHS$k$NL"; CARRY="$CARRY $id"; KITIDS="$KITIDS $id"; say "carried from the kit: ${k##*/} ($id)"
  done
  [ -n "$CARRY" ] || die "--kit-kexts names a folder with no kext in it. Nothing was changed"
fi
for id in $GFXIDS; do [ $PC = 1 ] && ! is_gfx "$id" && continue
  # A driver the kit carries is linked from the kit. Tahoe's copy of it (the community package installed in macOS 26)
  # stays behind: copied into the same link folder it was written over the kit's, and it was named twice.
  case " $KITIDS " in *" $id "*) say "Tahoe's own copy of $id stays behind: the kit carries it"; continue;; esac
  k=$(kext_of "$id") || continue; KEXTPATHS="$KEXTPATHS$k$NL"; CARRY="$CARRY $id"
  # The Intel set's kexts do not pull Tahoe's /System AppleIntel*.bundle (Kaby Lake and newer): nothing on these chips
  # uses them, and Tahoe's AppleIntelGraphicsShared.bundle holds libigc.dylib under the same name as the set's own.
  case "$id" in *AMD*) VENDORS="$VENDORS AMD";; *AppleIntel*Graphics*|*AppleIntel*Framebuffer*) intel_set_kext "$k" || VENDORS="$VENDORS AppleIntel";; *nvidia*|*NVDA*|*GeForce*) VENDORS="$VENDORS GeForce NVDA";; esac; done
[ -n "$CARRY" ] || die "found no driver of this machine's Tahoe to carry over. Nothing was changed"
# A Mac whose keyboard and trackpad sit on the SPI bus has neither at the login window unless one SPI driver is carried
# from its Tahoe or is already in macOS 27's own collections. Said before anything is changed, not found at first boot.
# (the pattern is a name match: the bundle IDs of Apple's SPI drivers are UNVERIFIED here)
if [ "$SPI" = 1 ] && ! { printf '%s\n' $CARRY; printf '%s\n' ${in27:-}; } | grep -qiE 'SPI|Multitouch'; then
  die "$REAL has its keyboard and trackpad on an SPI bus, and none of the drivers for that bus is among those to carry or already in macOS 27: its keyboard and trackpad would not work there. Keep this Mac's Tahoe as the start-up system. Nothing was changed"
fi
# Drivers whose folder names a program and holds none: their code is only in Tahoe's kernel collection.
pb() { /usr/libexec/PlistBuddy -c "Print :$2" "$1/Contents/Info.plist" 2>/dev/null; }
needs_code() { local e; e=$(pb "$1" CFBundleExecutable) || return 1; [ -n "$e" ] && [ ! -f "$1/Contents/MacOS/$e" ]; }
NOCODE=""; NOCODE_N=0
while IFS= read -r k; do [ -n "$k" ] || continue; needs_code "$k" && { NOCODE="$NOCODE$k$NL"; NOCODE_N=$((NOCODE_N + 1)); }; done <<< "$KEXTPATHS"
KDK_KIND=""; KDK_DMG=""; KDK_URL=""; KDK_HOME=""
if [ "$NOCODE_N" -gt 0 ]; then
  [ -n "$TBUILD" ] || TBUILD=$(sw_vers -buildVersion 2>/dev/null)
  [ -n "$TVER" ] || TVER=$(sw_vers -productVersion 2>/dev/null)
  [ -n "$TBUILD" ] && [ -n "$TVER" ] || die "could not read this Tahoe's version and build, needed to find its Kernel Debug Kit. Nothing was changed"
  say "$NOCODE_N of these drivers keep their code only in Tahoe's kernel collection: $(while IFS= read -r k; do [ -n "$k" ] && printf '%s ' "${k##*/}"; done <<< "$NOCODE")"
  KDK_DMG="$STATE/kdk/Kernel_Debug_Kit_${TVER}_build_${TBUILD}.dmg"; KDK_HOME=$KDK_DMG
  KDK_URL="$KDK_URL_BASE/$TBUILD/Kernel_Debug_Kit_${TVER}_build_${TBUILD}.dmg"
  if [ -n "$KDK" ]; then
    if [ -d "$KDK/System/Library/Extensions" ]; then KDK_KIND=folder
    elif [ -f "$KDK" ]; then KDK_KIND=image; KDK_DMG=$KDK
    else die "--kdk: $KDK is neither a Kernel Debug Kit folder nor its disk image. Nothing was changed"; fi
  else
    for d in "$KDK_INSTALLED"/KDK_*_"$TBUILD".kdk; do [ -d "$d/System/Library/Extensions" ] && { KDK=$d; KDK_KIND=folder; break; }; done
    if [ -z "$KDK_KIND" ]; then if [ -s "$KDK_DMG" ]; then KDK_KIND=image; else KDK_KIND=download; fi; fi
  fi
  case "$KDK_KIND" in
    folder) say "their code comes from the Kernel Debug Kit at $KDK";;
    image) say "their code comes from the Kernel Debug Kit image $KDK_DMG (its package must be signed by Apple)";;
    download) say "their code comes from Apple's Kernel Debug Kit for macOS $TVER ($TBUILD): about 1.2 GB will be downloaded from $KDK_URL";;
  esac
fi
# an array, like DIRS: these paths are on a Tahoe volume that is often named "Mac OS"
BUNDLES=(); for d in "${DIRS[@]}"; do for v in $(echo $VENDORS | tr ' ' '\n' | sort -u); do for b in "$d"/$v*.bundle; do [ -d "$b" ] && BUNDLES+=("$b"); done; done; done
# The GCN set's bundles go to macOS 27's /Library/GPUBundles, where its kexts look (AGM / AGG are its short links).
GBUNDLES=()
if [ -n "$GBDIR" ] && printf '%s\n' $CARRY | grep -q '^com\.nullmoth\.legacy\.'; then
  for b in "$GBDIR"/AMD*.bundle "$GBDIR"/AGM.bundle "$GBDIR"/AGG.bundle; do [ -e "$b" ] && GBUNDLES+=("$b"); done
  [ ${#GBUNDLES[@]} -gt 0 ] || say "note: the AMD GCN set's kexts are carried but its bundles were not found in $GBDIR"
fi
# 1401's Kepler set (package/kepler: Apple's macOS 11 GeForce drivers) keeps its Metal, OpenGL, video and compiler pieces in
# Tahoe's /Library/GPUBundles too (GeForce*.bundle and GeForceKepler/), and GeForce.kext names them there.
if [ -n "$GBDIR" ] && printf '%s\n' $CARRY | grep -qx 'com\.apple\.GeForce'; then
  n0=${#GBUNDLES[@]}
  for b in "$GBDIR"/GeForce*.bundle "$GBDIR"/GeForceKepler; do [ -e "$b" ] && GBUNDLES+=("$b"); done
  [ ${#GBUNDLES[@]} -gt "$n0" ] || say "note: the Kepler set's GeForce.kext is carried but its bundles were not found in $GBDIR"
fi
# 1401's Intel HD 4000 / Haswell / Broadwell set: each accelerator names its Metal, OpenGL and video bundles as
# ../../../Library/GPUBundles/<name> (package/inteligpu/intel_fix.py), and those load the set's own
# AppleIntelGraphicsShared.bundle and its GPUCompiler 3802 copy, IntelLegacyGPUCompiler/, from there (intel_paths.py).
# The same per-generation list install-inteligpu.sh (gen_bundles) places on Tahoe goes to macOS 27's /Library/GPUBundles.
# Each bundle and each compiler library must pass codesign -v, the check that installer made before placing them: one
# that fails would be loaded into macOS 27's window server, so the run stops before anything is changed.
if [ -n "$INTEL_ACCEL" ]; then
  if [ -z "$GBDIR" ]; then say "note: the Intel HD 4000 - Broadwell set's kexts are carried but no Tahoe /Library/GPUBundles was given: no Metal or OpenGL on macOS 27"
  else
    want=""; miss=""; ngb=0
    for a in $INTEL_ACCEL; do a=${a%.kext}
      case "$a" in AppleIntelHD4000Graphics) v=AppleIntelIVBVA;; AppleIntelHD5000Graphics) v=AppleIntelHSWVA;; *) v=AppleIntelBDWGraphicsVAME;; esac
      want="$want ${a}MTLDriver.bundle ${a}GLDriver.bundle ${a}VADriver.bundle $v.bundle"; done
    for b in $(printf '%s\n' $want AppleIntelGraphicsShared.bundle IntelLegacyGPUCompiler | awk '!seen[$0]++'); do
      if [ ! -d "$GBDIR/$b" ]; then miss="$miss $b"; continue; fi
      if [ "$b" = IntelLegacyGPUCompiler ]; then
        nd=0; for f in "$GBDIR/$b"/*.dylib; do [ -f "$f" ] || continue; nd=$((nd + 1))
          "$CODESIGN" -v "$f" >/dev/null 2>&1 || die "the Intel set's $b/${f##*/} fails its code-signature check, so it is not carried: turn the set off and on again in 1401 on this Tahoe. Nothing was changed"; done
        [ "$nd" -gt 0 ] || { miss="$miss $b(no libraries)"; continue; }
      else
        "$CODESIGN" -v "$GBDIR/$b" >/dev/null 2>&1 || die "the Intel set's $b fails its code-signature check, so it is not carried: turn the set off and on again in 1401 on this Tahoe. Nothing was changed"
      fi
      GBUNDLES+=("$GBDIR/$b"); ngb=$((ngb + 1)); done
    say "Intel HD 4000 - Broadwell set:$INTEL_ACCEL carried with $ngb of its bundles for macOS 27's /Library/GPUBundles"
    [ -z "$miss" ] || say "note: the Intel HD 4000 - Broadwell set's kexts are carried but these were not found in $GBDIR:$miss (the display works; Metal and OpenGL need them)"
  fi
fi
# b00t0x's WhateverXe Graphics package (installed in macOS 26.7 or later by the 1401 Mac app's Intel Xe graphics switch):
# Metal, OpenGL, video decode, OpenCL and the shader compiler adapter, all in Tahoe's /Library/GPUBundles. The code is in the
# bundles themselves (nothing in Tahoe's shared library cache, no Kernel Debug Kit). They are signed by the package's own
# CA, so codesign -v checks the seal only. XeCompilerAdapter and XeOpenCL have no Info.plist: their libraries are
# checked one by one. Metal, OpenGL and the adapter are required, video and OpenCL are carried when they are there.
if [ "$XE_ACCEL" = 1 ]; then
  if [ -z "$GBDIR" ]; then say "note: WhateverXe's kexts are carried but no Tahoe /Library/GPUBundles was given: no Metal or OpenGL on macOS 27"
  else
    miss=""; ngb=0
    for b in AppleIntelTGLGraphicsMTLDriver.bundle AppleIntelTGLGraphicsGLDriver.bundle XeCompilerAdapter.bundle \
             AppleIntelTGLGraphicsVADriver.bundle XeOpenCL; do
      if [ ! -d "$GBDIR/$b" ]; then miss="$miss $b"; continue; fi
      case "$b" in
        XeOpenCL|XeCompilerAdapter.bundle)
          nd=0; for f in "$GBDIR/$b"/*.dylib "$GBDIR/$b"/Contents/MacOS/*.dylib; do [ -f "$f" ] || continue; nd=$((nd + 1))
            "$CODESIGN" -v "$f" >/dev/null 2>&1 || die "WhateverXe's $b/${f##*/} fails its code-signature check, so it is not carried: install WhateverXe Graphics again in macOS 26.7 or later (1401, Intel Xe graphics). Nothing was changed"; done
          [ "$nd" -gt 0 ] || { miss="$miss $b(no libraries)"; continue; };;
        *) "$CODESIGN" -v "$GBDIR/$b" >/dev/null 2>&1 || die "WhateverXe's $b fails its code-signature check, so it is not carried: install WhateverXe Graphics again in macOS 26.7 or later (1401, Intel Xe graphics). Nothing was changed";;
      esac
      GBUNDLES+=("$GBDIR/$b"); ngb=$((ngb + 1)); done
    say "WhateverXe Intel Xe graphics: AppleIntelTGLGraphics carried with $ngb of its bundles for macOS 27's /Library/GPUBundles"
    case "$miss" in *MTLDriver*|*GLDriver*|*XeCompilerAdapter*) die "WhateverXe's kexts are here but these of its bundles are not in $GBDIR:$miss. Install WhateverXe Graphics again in macOS 26.7 or later, restart, then run Golden Gate again. Nothing was changed";; esac
    [ -z "$miss" ] || say "note: WhateverXe's video or OpenCL bundle was not found in $GBDIR:$miss (Metal and OpenGL do not need it)"
  fi
fi
# MAC-M3: a Mac whose only graphics (or whose display graphics) is an Ivy Bridge, Haswell or Broadwell Intel chip runs macOS 26
# on that chip's older Metal driver, which Tahoe itself no longer carries: it is there only if the user ran the graphics
# patch on this Tahoe. Without it there is nothing to carry for the display, so stop here, before anything is changed.
# UNVERIFIED: the exact bundle names of the Metal 3802 driver and the compiler build are not checked; any Intel graphics
# driver among those loaded counts.
if [ $PC = 0 ]; then case "$MODEL" in
  Macmini6,*|Macmini7,1|MacBook8,1|MacBookAir5,*|MacBookAir6,*|MacBookAir7,*|MacBookPro9,*|MacBookPro10,*|MacBookPro11,[1-3]|MacBookPro12,1|iMac13,*|iMac14,*|iMac16,*)
    printf '%s\n' $CARRY | grep -qE '^com\.apple\.(driver|kext)\.AppleIntel.*(Graphics|Framebuffer)' ||
      die "$REAL runs on an older Intel graphics chip, and this Mac's Tahoe has no driver for it loaded: this Mac needs OCLP's graphics patch on Tahoe first. Nothing was changed";;
esac; fi
# Wi-Fi: Apple has no Broadcom card driver in macOS 27's own collections, so the ones this Mac's Tahoe loaded are carried
# like the graphics drivers. Whether 27's airportd can use them is untested (MAC-M1): said here so a report carries it.
WIFI=$(printf '%s\n' $CARRY | grep -iE 'AirPort|IO80211|Brcm' | tr '\n' ' ')
[ -n "$WIFI" ] && [ $PC = 0 ] && say "Wi-Fi drivers carried from this Mac's Tahoe: ${WIFI% } (macOS 27's Wi-Fi service using them is untested)"
say "this Mac's Tahoe: $(echo $CARRY | wc -w | tr -d ' ') drivers that macOS 27 lacks, ${#BUNDLES[@]} graphics bundles"
# Graphics bundles that name a program and hold none (their code is in Tahoe's shared library cache) are named, so a
# report shows them: they are copied as they are.
for b in ${BUNDLES[@]+"${BUNDLES[@]}"}; do needs_code "$b" && say "note: ${b##*/} holds no program of its own on this Tahoe"; done
# Graphics programs Tahoe keeps only in its shared library cache (Intel Kaby Lake / Ice Lake Metal and OpenGL, AMD
# Vega and Navi Metal, AMDShared, the per-family shader compilers, AMD video decode). macOS 27's own cache has none of
# them, so each one this Mac's bundles name is rebuilt from this Mac's cache as a standalone file (dscx/rebuild.py)
# and placed inside the copied bundle. Haswell and later Macs use the x86_64h cache; older ones the x86_64 one.
# an array for the same reason as DIRS (GG_DSCDIRS, a test override, is space-separated)
if [ -n "${GG_DSCDIRS:-}" ]; then read -r -a DSCDIRS <<< "$GG_DSCDIRS"
elif [ -n "$TROOT" ]; then DSCDIRS=(); [ -n "$TCRYPT" ] && DSCDIRS=("$TCRYPT/System/Library/dyld"); DSCDIRS+=("$TROOT/System/Library/dyld")
else DSCDIRS=(/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld /System/Cryptexes/OS/System/Library/dyld /System/Library/dyld); fi
DSC=""
for arch in x86_64h x86_64; do
  [ "$arch" = x86_64h ] && [ "$(sysctl -n hw.optional.avx2_0 2>/dev/null)" != 1 ] && continue
  for dd in "${DSCDIRS[@]}"; do [ -f "$dd/dyld_shared_cache_$arch" ] && [ -f "$dd/dyld_shared_cache_$arch.map" ] && { DSC="$dd/dyld_shared_cache_$arch"; break 2; }; done
done
FROMCACHE=""; FROMCACHE_N=0
if [ -n "$DSC" ]; then
  for b in ${BUNDLES[@]+"${BUNDLES[@]}"}; do
    while IFS= read -r ip; do
      [ -n "$ip" ] || continue
      [ -e "$b${ip#*/${b##*/}}" ] && continue
      FROMCACHE="$FROMCACHE$ip$NL"; FROMCACHE_N=$((FROMCACHE_N + 1))
    done < <(grep -o "^/System/Library/Extensions/${b##*/}/Contents/[^ ]*" "$DSC.map" | sort -u)
  done
  FROMCACHE=$(printf %s "$FROMCACHE" | sort -u); [ -n "$FROMCACHE" ] && FROMCACHE="$FROMCACHE$NL"; FROMCACHE_N=$(printf %s "$FROMCACHE" | grep -c .)
  [ "$FROMCACHE_N" -gt 0 ] && say "$FROMCACHE_N graphics programs are only in this Tahoe's ${DSC##*/}: they are rebuilt from it"
else
  for b in ${BUNDLES[@]+"${BUNDLES[@]}"}; do needs_code "$b" && say "note: ${b##*/} holds no program and no system cache was found to rebuild it from"; done
fi
# Both the shader-compiler hook and the cache rebuild run in the kit's own ggmacho (universal, no developer tools)
[ -x "$PAYLOAD/ggmacho" ] || die "the kit's ggmacho is missing or not runnable. Nothing was changed"
# The collection loader comes from the NVIDIA package beside this one. macOS 27 loads an auxiliary collection through
# kernelmanagerd, which does not run translated, so drivers placed without the loader would never load at all. Checked
# here, before anything is written, and said in a dry run as well.
# The package carries the loader at the kit's own path, and earlier kits carried it at the old Apple-style one.
# install-driver.sh:524 looks it up the same way. A kit since Beta 8 has only the first, so looking only at the second
# made this package refuse every install (field: that refusal, 8 times in 12-09..12-14).
LOADER=""
if [ "$AUX_HELPERS" = 1 ]; then          # the names come from the helpers; without them there is nothing to look up
  LOADER="$PAYLOAD/../driver/payload$(aux_bin_path)"
  [ -f "$LOADER" ] || LOADER="$PAYLOAD/../driver/payload$(aux_old_bin_path)"
fi
# A dry run says what it found and goes on, so a preflight on a machine without the NVIDIA package beside this one
# still reports everything else. An install stops: drivers placed with nothing to load them are worse than none.
if [ -n "$LOADER" ] && [ -f "$LOADER" ]; then
  say "the collection loader was found beside this package"
elif [ "$MODE" = --apply ]; then
  die "the NVIDIA package's collection loader is not beside this one; the drivers would be placed with nothing to load them. Nothing was changed"
else
  say "note: the NVIDIA package's collection loader is not beside this one; an install would stop here"
fi
# A dry run links the collection too, in the private work folder only, so a set of drivers that does not link is
# known before anything is installed. It ends after the link; nothing below that point runs in a dry run.
DRY=0; [ "$MODE" = --apply ] || DRY=1

WORK=$(mktemp -d /private/var/tmp/gg-apple.XXXXXX) || die "no private work folder"
trap 'rm -rf "$WORK" ${KTOOLS:+"$KTOOLS"}' EXIT
# A dry run downloads the Debug Kit into the work folder, which is removed when it ends: nothing goes on the volumes.
# With --kdk-keep it goes to the caller's private folder instead, so the install can be given it with --kdk and the
# 1.2 GB is downloaded once.
[ $DRY = 1 ] && [ "$KDK_KIND" = download ] && KDK_DMG="${KDK_KEEP:-$WORK/kdk-image}/${KDK_DMG##*/}"
echo "STEP linking the auxiliary kernel collection"
mkdir "$WORK/repo"
while IFS= read -r k; do [ -n "$k" ] || continue; cp -RX "$k" "$WORK/repo/" || die "could not copy ${k##*/}"; done <<< "$KEXTPATHS"
cp -RX "$P/Library/Extensions/NMXAudio.kext" "$WORK/repo/" || die "could not copy NMXAudio.kext"
if [ "$NOCODE_N" -gt 0 ]; then
  echo "STEP getting the code of $NOCODE_N drivers from the Kernel Debug Kit"
  KROOT=""; KDEV=""
  if [ "$KDK_KIND" = folder ]; then KROOT=$KDK
  else
    free=$(df -g "$WORK" 2>/dev/null | awk 'NR==2 {print $4}')
    [ -n "$free" ] && [ "$free" -ge "$KDK_NEED_GB" ] || die "${free:-an unknown number of} GB are free where the Kernel Debug Kit would be opened; $KDK_NEED_GB GB are needed. Nothing was changed"
    if [ "$KDK_KIND" = download ]; then
      mkdir -p "${KDK_DMG%/*}" || die "could not make ${KDK_DMG%/*}. Nothing was changed"
      "$CURL" -sS -f -L -C - --proto =https --proto-redir =https -o "$KDK_DMG.part" --connect-timeout 30 --retry 20 --retry-delay 5 \
        --retry-all-errors --speed-limit 1024 --speed-time 120 "$KDK_URL" ||
        die "the Kernel Debug Kit for macOS $TVER ($TBUILD) could not be downloaded from $KDK_URL. Get 'Kernel Debug Kit $TVER build $TBUILD' from Apple's developer downloads, install it, and run this again (a started download is kept and continued). Nothing was changed"
      mv -f "$KDK_DMG.part" "$KDK_DMG" || die "could not keep the downloaded kit. Nothing was changed"
    fi
    out=$("$HDIUTIL" attach -readonly -nobrowse -noautoopen -mountrandom "$WORK" "$KDK_DMG" 2>&1) || die "could not open the Kernel Debug Kit image $KDK_DMG (delete it to download it again). Nothing was changed"
    KDEV=$(printf '%s\n' "$out" | awk '$1 ~ /^\/dev\/disk[0-9]+$/ {print $1; exit}')
    kmp=$(printf '%s\n' "$out" | awk -F'\t' '$NF ~ /^\// {print $NF; exit}')
    trap '[ -n "$KDEV" ] && "$HDIUTIL" detach "$KDEV" -quiet 2>/dev/null; rm -rf "$WORK" ${KTOOLS:+"$KTOOLS"}' EXIT
    [ -f "$kmp/KernelDebugKit.pkg" ] || die "the image holds no KernelDebugKit.pkg. Nothing was changed"
    # The image came from outside: only a package Apple signed is opened.
    # pkgutil must succeed, and its own status line (the first one, whole) must say Apple signed it: a name inside
    # a certificate cannot stand in for that line.
    sig=$("$PKGUTIL" --check-signature "$kmp/KernelDebugKit.pkg" 2>/dev/null) &&
      [ "$(printf '%s\n' "$sig" | awk '/^ *Status:/ {sub(/^ */, ""); sub(/ *$/, ""); print; exit}')" = "Status: signed Apple Software" ] ||
      die "the Kernel Debug Kit package in $KDK_DMG is not signed by Apple; it is not used (delete the image to download it again). Nothing was changed"
    "$PKGUTIL" --expand-full "$kmp/KernelDebugKit.pkg" "$WORK/kdk" >/dev/null 2>&1 || die "could not open the Kernel Debug Kit's package. Nothing was changed"
    "$HDIUTIL" detach "$KDEV" -quiet 2>/dev/null && KDEV=""
    KROOT="$WORK/kdk/KDK.pkg/Payload"
  fi
  [ -d "$KROOT/System/Library/Extensions" ] || die "the Kernel Debug Kit holds no System/Library/Extensions. Nothing was changed"
  while IFS= read -r k; do [ -n "$k" ] || continue
    id=$(pb "$k" CFBundleIdentifier); ver=$(pb "$k" CFBundleVersion); exe=$(pb "$k" CFBundleExecutable); found=""
    for c in "$KROOT/System/Library/Extensions/${k##*/}" "$KROOT"/System/Library/Extensions/*.kext/Contents/PlugIns/"${k##*/}"; do
      [ -d "$c" ] && [ "$(pb "$c" CFBundleIdentifier)" = "$id" ] && { found=$c; break; }; done
    # A driver that is not graphics and whose code the Debug Kit does not hold is left out, not a reason to stop: on an
    # iMac19,1 Tahoe's AppleHDA and AppleHV were code-less (their code lived only in that Mac's patched collection) and
    # Apple's Debug Kit for the build has neither (measured: KDK 25G241, 720 kexts, no AppleHDA, no AppleHV). macOS 27
    # plays sound through the kit's own audio driver and does not need the hypervisor driver. Graphics still stops.
    nocode_drop() { gfx_essential "$id" && die "$1. Nothing was changed"
      say "left out ($1; macOS 27 starts without it): $id"; rm -rf "$WORK/repo/${k##*/}"
      CARRY=$(for c in $CARRY; do [ "$c" = "$id" ] || printf '%s ' "$c"; done); CARRY=${CARRY% }; }
    [ -n "$found" ] || { nocode_drop "the Kernel Debug Kit has no ${k##*/} ($id)"; continue; }
    [ "$(pb "$found" CFBundleVersion)" = "$ver" ] ||
      die "the Kernel Debug Kit's ${k##*/} is version $(pb "$found" CFBundleVersion) and this Tahoe's is $ver: the kit is for another build. Nothing was changed"
    # lipo is a developer tool: without Apple's Command Line Tools every kit's first driver read as "no Intel program"
    # (Beta 6 reports, four kexts). /usr/bin/file is part of macOS itself.
    [ -f "$found/Contents/MacOS/$exe" ] && /usr/bin/file -b "$found/Contents/MacOS/$exe" 2>/dev/null | grep -qw x86_64 ||
      { nocode_drop "the Kernel Debug Kit's ${k##*/} holds no Intel program"; continue; }
    rm -rf "$WORK/repo/${k##*/}" && cp -RX "$found" "$WORK/repo/" || die "could not copy ${k##*/} from the Kernel Debug Kit. Nothing was changed"
    say "${k##*/} $ver: code from the Kernel Debug Kit"
  done <<< "$NOCODE"
  rm -rf "$WORK/kdk"
fi
chown -R root:wheel "$WORK/repo"; chmod -R go-w "$WORK/repo"
IDS="com.nullmoth.NMXAudio $CARRY"
# The collection is one file for every NullMoth package: the extensions an earlier package placed stay in it, and the
# union is refused before anything is written when two bundles define the same OSMetaClass.
UNION=$(for k in "$WORK"/repo/*.kext; do [ -d "$k" ] && printf '%s\n' "$k"; done)
while IFS= read -r k; do [ -n "$k" ] || continue
  [ -d "$WORK/repo/${k##*/}" ] && continue
  id=$(kc_bundle_id "$k"); [ -n "$id" ] || continue
  cp -RX "$k" "$WORK/repo/" || die "could not copy ${k##*/}. Nothing was changed"
  IDS="$IDS $id"; UNION="$UNION$NL$WORK/repo/${k##*/}"; say "kept in the collection from an earlier package: ${k##*/}"
done <<< "$(kc_installed_kexts "$DATA" apple)"
chown -R root:wheel "$WORK/repo"; chmod -R go-w "$WORK/repo"
clash=$(printf '%s\n' "$UNION" | kc_clash_gate) || die "two extensions in the collection define the same class, and the kernel would refuse it at start: $clash. Nothing was changed"
# When kmutil refuses, its own words go to a log the support-log collector reads, so the next report carries the evidence:
# exit code, the attempt, the drivers asked for, and the end of kmutil's output. Bounded (last 300 lines, 24 KB); the work
# folder is written as <work> and the home folder as ~.
kmutil_evidence() {   # $1 = what stopped
  [ $DRY = 1 ] && return 0   # a dry run writes nothing outside its work folder; kmutil's last lines are shown instead
  local f="$DATA/Library/NullMoth/golden-gate/apple-kmutil-failure.log"
  mkdir -p "$(dirname "$f")" 2>/dev/null || return 0
  { echo "== $(date '+%Y-%m-%d %H:%M:%S') $1"
    echo "kmutil exit code: ${kmrc:-unknown}; attempt ${try:-?}; drivers asked for: $(echo $IDS | wc -w | tr -d ' ')"
    echo "$IDS"
    [ -f "$WORK/aux.kc" ] && echo "(a collection file exists)" || echo "(no collection file was written)"
    tail -n 300 "$WORK/kmutil.log" 2>/dev/null | sed -e "s#$WORK#<work>#g" -e "s#/Users/[^/ ]*#~#g" | tail -c 24000
    echo; } >> "$f" 2>/dev/null
  [ -f "$f" ] && [ "$(wc -c < "$f")" -gt 60000 ] && { tail -c 40000 "$f" > "$f.new" && mv "$f.new" "$f"; }
  return 0
}
# The drivers do not link. A dry run ends with code 3 so the caller can tell this from other refusals; an install stops.
nolink() { [ $DRY = 1 ] && { echo "STOP $*"; exit 3; }; die "$*"; }
# A Tahoe driver that needs something macOS 27 does not have cannot link. kmutil names it ("Could not use 'id'"); it is
# left out, said so, and the rest are linked again. The audio driver and at least one other must remain.
for try in 1 2 3 4 5 6 7 8 9 10 11 12; do
  args=""; for id in $IDS; do args="$args -b $id"; done
  rm -f "$WORK/aux.kc"
  # shellcheck disable=SC2086
  kmrc=0
  "$KMUTIL" create -n aux -a x86_64 --allow-missing-kdk --build 26B123 -z --no-authentication --kernel "$KERNEL" \
    -B "$BOOTKC" -S "$SYSKC" --repository "$WORK/repo" -x $args -A "$WORK/aux.kc" > "$WORK/kmutil.log" 2>&1 || kmrc=$?
  [ "$kmrc" = 0 ] && [ -f "$WORK/aux.kc" ] && break
  bad=$(grep -oE "Could not use '[^']+'|Unable to resolve dependencies: '[^']+'" "$WORK/kmutil.log" | sed -E "s/.*'([^']+)'/\1/" | sort -u)
  [ -n "$bad" ] || { kmutil_evidence "kmutil refused with nothing it could name"; grep -v '^$' "$WORK/kmutil.log" | tail -12; nolink "the drivers did not link against the macOS 27.2 collections. Nothing was changed"; }
  for b in $bad; do [ "$b" = com.nullmoth.NMXAudio ] && die "the audio driver did not link. Nothing was changed"; say "left out (does not link on macOS 27): $b"; done
  # kmutil may name a driver that is not on the list: one a listed driver needs, or one kept inside a listed
  # driver's bundle. The listed drivers that need it or hold it are the ones to leave out.
  drop=""
  for b in $bad; do
    case " $IDS " in *" $b "*) drop="$drop $b"; continue;; esac
    while IFS= read -r pl; do [ -n "$pl" ] || continue
      top=${pl#"$WORK/repo/"}; top="$WORK/repo/${top%%/*}"
      for cand in "${pl%/Contents/Info.plist}" "$top"; do
        cid=$(pb "$cand" CFBundleIdentifier)
        case " $IDS " in *" $cid "*) case " $drop " in *" $cid "*) ;; *) drop="$drop $cid"; say "left out (needs $b): $cid";; esac;; esac
      done
    done <<< "$(grep -rlF --include=Info.plist "<key>$b</key>" "$WORK/repo" 2>/dev/null; grep -rlF --include=Info.plist "<string>$b</string>" "$WORK/repo" 2>/dev/null)"
  done
  [ -n "$drop" ] || { kmutil_evidence "kmutil named a driver nothing listed needs"; grep -v '^$' "$WORK/kmutil.log" | tail -12; nolink "the drivers did not link against the macOS 27.2 collections. Nothing was changed"; }
  for b in $drop; do [ "$b" = com.nullmoth.NMXAudio ] && die "the audio driver did not link. Nothing was changed"; done
  # The kit carries these for the card; left out, the card would start with nothing of its driver.
  for b in $drop; do case " $KITIDS " in *" $b "*) kmutil_evidence "the kit's own $b does not link"
    nolink "the kit's own $b does not link against the macOS 27.2 collections. Nothing was changed";; esac; done
  IDS=$(printf '%s\n' $IDS | grep -vxF -f <(printf '%s\n' $drop) | tr '\n' ' ')
done
[ -f "$WORK/aux.kc" ] || { kmutil_evidence "kmutil wrote no collection"; nolink "kmutil wrote no collection. Nothing was changed"; }
inside=$("$KMUTIL" inspect -A "$WORK/aux.kc" -B "$BOOTKC" -S "$SYSKC" 2>/dev/null)
[ -n "$inside" ] || die "the new collection could not be read back. Nothing was changed"
# The linker can leave a listed driver out without an error. The audio driver must be there; any other is said and
# left out, and the graphics check below decides whether what remains can show a picture.
kept=""
for id in $IDS; do
  if printf '%s\n' "$inside" | grep -qF "$id"; then kept="$kept $id"
  elif [ "$id" = com.nullmoth.NMXAudio ]; then die "linked, but $id is not in the collection. Nothing was changed"
  else say "left out (the linker did not place it): $id"; fi
done
IDS=${kept# }
# The kit's own kexts are matched as whole names: com.arcxe.driver.ArcXe is found inside com.arcxe.driver.ArcXeFB.
for id in $KITIDS; do printf '%s\n' "$inside" | grep -qwF -- "$id" || die "linked, but the kit's own $id is not in the collection. Nothing was changed"; done
# A Mac whose graphics driver was left out above would start macOS 27 with no display. Refuse rather than place it.
# The kit's own kexts for the card are its graphics driver whatever they are called, and each is in the collection by now.
[ -n "$KITIDS" ] || printf '%s\n' $IDS | grep -qE 'Framebuffer|Graphics|AMDFramebuffer|AMD7000Controller|AMDRadeonX|NVDA|GeForce' ||
  nolink "none of this Mac's graphics drivers links against macOS 27.2 (left out above), so it would start with no display. Nothing was changed"
say "linked: $(stat -f %z "$WORK/aux.kc") bytes, $(echo $IDS | wc -w | tr -d ' ') extensions"
[ $DRY = 0 ] || { echo "dry run finished; nothing was changed. Run again with --apply to install."; exit 0; }

HOOKIT=0; src=""
for d in "${DIRS[@]}"; do [ -f "$d/$IL" ] && src="$d/$IL" && break; [ -f "$d/AMDShared.bundle/Contents/PlugIns/libAMDIL902.dylib" ] && src="$d/AMDShared.bundle/Contents/PlugIns/libAMDIL902.dylib" && break; done
if [ -n "$src" ] && [ "$(stat -f %z "$src")" = "$IL_SIZE" ]; then
  echo "STEP preparing the shader compiler"
  "$PAYLOAD/ggmacho" addlc "$src" "$WORK/libAMDIL902.dylib" "$HOOK" >/dev/null || die "could not add the shader hook. Nothing was changed"
  codesign -f -s - "$WORK/libAMDIL902.dylib" >/dev/null 2>&1 || die "could not sign the patched shader compiler. Nothing was changed"
  HOOKIT=1
elif [ -n "$src" ]; then say "this Tahoe's AMD shader compiler is another build; it is copied unchanged"; fi

# Two helpers for the drawing library on this card, loaded by its Metal driver:
#  - amd_onequeue keeps the window server's work on one queue (two queues strobed the glass effects) and, in every other
#    program, loads rbdest;
#  - rbdest hands the drawing library a corrected copy of its shader file (this card's shader compiler reads the wrong
#    table entry for a signed 16-bit index from 128 up, which left the edges of icons and widgets patchy) and gives the
#    blend modes that read the picture underneath a copy of it. It only acts on a shader file whose SHA-256 it knows.
# The driver is changed only when it is the measured build; one already carrying the helper is left as it is.
BRONZEIT=0; BRONZE_NEW=""
if [ "$HOOKIT" = 1 ] && [ -f "$(psrc "$ONEQ")" ] && [ -f "$(psrc "$RBD")" ]; then
  for b in ${BUNDLES[@]+"${BUNDLES[@]}"}; do
    [ "${b##*/}" = "$BRONZE" ] || continue
    bx="$b/Contents/MacOS/AMDMTLBronzeDriver"
    [ -f "$bx" ] || continue
    if grep -qF "$ONEQ" "$bx"; then BRONZEIT=1
    elif [ "$(stat -f %z "$bx")" = "$BRONZE_SIZE" ]; then
      echo "STEP preparing the Metal driver"
      rm -rf "$WORK/$BRONZE" && cp -RX "$b" "$WORK/$BRONZE" || die "could not copy the Metal driver. Nothing was changed"
      rm -f "$WORK/$BRONZE/Contents/MacOS/AMDMTLBronzeDriver"
      "$PAYLOAD/ggmacho" addlc "$bx" "$WORK/$BRONZE/Contents/MacOS/AMDMTLBronzeDriver" "$ONEQ" >/dev/null \
        || die "could not add the drawing helper to the Metal driver. Nothing was changed"
      codesign -f -s - -i com.apple.AMDMTLBronzeDriver "$WORK/$BRONZE/Contents/MacOS/AMDMTLBronzeDriver" >/dev/null 2>&1 \
        || die "could not sign the patched Metal driver. Nothing was changed"
      BRONZEIT=1; BRONZE_NEW="$WORK/$BRONZE"
    else say "this Tahoe's AMD Metal driver is another build; it is copied unchanged"; fi
  done
fi

if [ "$FROMCACHE_N" -gt 0 ]; then
  echo "STEP rebuilding $FROMCACHE_N graphics programs from ${DSC##*/}"
  # One that cannot be rebuilt is left out by name: that graphics family then draws on the CPU, nothing else changes
  while IFS= read -r ip; do [ -n "$ip" ] || continue
    mkdir -p "$WORK/dscx${ip%/*}"
    if out=$("$PAYLOAD/ggmacho" rebuild "$DSC" "$ip" "$WORK/dscx$ip" 2>&1) && codesign -f -s - "$WORK/dscx$ip" >/dev/null 2>&1; then
      say "rebuilt ${ip##*/}"
    else rm -f "$WORK/dscx$ip"; say "left out (could not rebuild: $(echo "$out" | tail -1)): ${ip##*/}"; fi
  done <<< "$FROMCACHE"
fi
echo "STEP placing"
if mount | grep -F " on $SYS (" | grep -q 'read-only'; then
  /sbin/mount -uw "$SYS" 2>/dev/null
  mount | grep -F " on $SYS (" | grep -q 'read-only' && die "the macOS 27 system volume is read-only and could not be made writable"
fi
mkdir -p "$STATE" "$KEPT" || die "could not make $STATE"; chmod 700 "$KEPT"; touch "$ADDED" # root only: a kept original keeps its set-id bit, and an old set-id copy must not stay runnable after Apple patches the one in place
# From Tahoe: record what it has loaded, so a later run on macOS 27 (a newer kit) carries the same drivers.
[ -z "$TROOT" ] && [ -z "$TAHOE_EXT" ] && kmutil showloaded --list-only 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i ~ /^com\./ || $i == "org.b00t0x.AppleIntelTGLCompat") print $i}' | sort -u > "$STATE/tahoe-loaded.list.new" && [ -s "$STATE/tahoe-loaded.list.new" ] && mv -f "$STATE/tahoe-loaded.list.new" "$STATE/tahoe-loaded.list"; rm -f "$STATE/tahoe-loaded.list.new"
keep() { local r k; [ -e "$1" ] || [ -L "$1" ] || return 0; r=$(rel "$1"); k="$KEPT/${r%%:*}${r#*:}"
  [ -e "$k" ] && return 0; grep -qxF "$r" "$ADDED" && return 0; mkdir -p "${k%/*}" && mv "$1" "$k" || die "could not keep $1"; }
# MEASURED on macOS 27.2: neither `cp -X` nor `ditto --noextattr --norsrc` drops com.apple.quarantine - the copy
# carries it (macOS applies it to the destination; only com.apple.provenance is left when it is removed). launchd
# refuses a job file that has it with error 155, and a kit unpacked from a downloaded archive has it on everything: a
# laptop reported every one of the kit's jobs refused that way, so the collection loader never ran and macOS 27 started
# with no driver at all. Removing the attribute is the only thing that works; do not "simplify" this back to cp -X.
unquarantine() { /usr/bin/xattr -dr com.apple.quarantine "$1" 2>/dev/null; return 0; }
put() {   # $1 = source (file or folder), $2 = destination, $3 = mode for a file
  keep "$2"; mkdir -p "${2%/*}" || die "could not make ${2%/*}"; rm -rf "$2.gg-new"
  # A copy that stopped part-way must not be moved into place as the whole thing: the original is already kept aside.
  if [ -d "$1" ]; then cp -RX "$1" "$2.gg-new" || { rm -rf "$2.gg-new"; die "could not copy $1 (the original is kept in $KEPT)"; }
    chown -R root:wheel "$2.gg-new"; chmod -R go-w "$2.gg-new"
  else cp -X "$1" "$2.gg-new" || { rm -f "$2.gg-new"; die "could not copy $1 (the original is kept in $KEPT)"; }
    chown root:wheel "$2.gg-new"; chmod "$3" "$2.gg-new"; fi
  unquarantine "$2.gg-new"
  rm -rf "$2" && mv -f "$2.gg-new" "$2" || die "could not place $2"
  grep -qxF "$(rel "$2")" "$ADDED" || rel "$2" >> "$ADDED"; }

# Spotlight on a Mac that the previous kit (Beta 7) set up: its boot kernel collection gets this kit's Sandbox stand-in
# fix (boot-spotlight.delta: the stand-in's bulk check writes "allowed" for each item, so Spotlight returns results).
# Only on macOS 27 itself and only from exactly the Beta 7 collection (checksum); anything else is left as it is. The
# boot collection's identity does not change, so the auxiliary collection still matches it.
KC_B7_BOOT=e8aadd4736a06f34b403ee256e419d673ba8d8b412e44c0fdb7df7f87acd55ca
KC_FIX_BOOT=46ec762055a482d6d3c8414a06e861deb1600211893576a8e09b8d69b2b11c3f
spotlight_fix() {
  local g pb sk t
  [ "$SYS" = / ] || return 0
  g=$(diskutil info / 2>/dev/null | awk -F': *' '/APFS Volume Group/{print $2}')
  pb=/System/Volumes/Preboot/$g/boot/System/Library/KernelCollections/BootKernelExtensions.kc
  sk=/System/Library/KernelCollections/BootKernelExtensions.kc
  [ -n "$g" ] && [ -f "$pb" ] || return 0
  [ "$(/usr/bin/shasum -a 256 "$pb" | awk '{print $1}')" = "$KC_B7_BOOT" ] || return 0
  if [ "$MODE" != --apply ]; then echo "  would give the boot kernel collection the Spotlight fix"; return 0; fi
  [ -f "$PAYLOAD/boot-spotlight.delta" ] || die "the package has no boot-spotlight.delta"
  t=$(mktemp -d /private/var/tmp/nmkc.XXXXXX) || die "could not make a folder for the kernel collection"
  bspatch "$pb" "$t/boot.kc" "$PAYLOAD/boot-spotlight.delta" && [ "$(/usr/bin/shasum -a 256 "$t/boot.kc" | awk '{print $1}')" = "$KC_FIX_BOOT" ] \
    || { rm -rf "$t"; die "the boot kernel collection could not be given the Spotlight fix; nothing was changed"; }
  mkdir -p "$STATE/kc-before" && cp -p "$pb" "$STATE/kc-before/preboot-BootKernelExtensions.kc" \
    && { [ ! -f "$sk" ] || cp -p "$sk" "$STATE/kc-before/system-BootKernelExtensions.kc"; } \
    || { rm -rf "$t"; die "could not keep the boot kernel collection in place; nothing was changed"; }
  mount | grep -q ' on / (.*read-only' && { /sbin/mount -uw / 2>/dev/null || { rm -rf "$t"; die "the system volume could not be made writable; nothing was changed"; }; }
  cp "$t/boot.kc" "$pb.nmnew" && cmp -s "$t/boot.kc" "$pb.nmnew" && mv -f "$pb.nmnew" "$pb" \
    && { [ ! -f "$sk" ] || { cp "$t/boot.kc" "$sk.nmnew" && cmp -s "$t/boot.kc" "$sk.nmnew" && mv -f "$sk.nmnew" "$sk"; }; } \
    || { rm -f "$pb.nmnew" "$sk.nmnew"; cp -p "$STATE/kc-before/preboot-BootKernelExtensions.kc" "$pb" 2>/dev/null
         [ ! -f "$STATE/kc-before/system-BootKernelExtensions.kc" ] || cp -p "$STATE/kc-before/system-BootKernelExtensions.kc" "$sk" 2>/dev/null
         rm -rf "$t"; die "the boot kernel collection could not be placed; the one that was there is back"; }
  rm -rf "$t"; say "boot kernel collection: Spotlight fix placed (the previous one is kept in $STATE/kc-before)"
}

main() {
spotlight_fix
# The helpers go in before the driver that loads them: a driver naming a missing library does not load at all.
mkdir -p "$DATA/Library/NullMoth/lib" || die "could not make /Library/NullMoth/lib"
chown root:wheel "$DATA/Library/NullMoth" "$DATA/Library/NullMoth/lib" 2>/dev/null; chmod 755 "$DATA/Library/NullMoth" "$DATA/Library/NullMoth/lib"
if [ "$BRONZEIT" = 1 ]; then put "$(psrc "$RBD")" "$DATA$RBD" 755; put "$(psrc "$ONEQ")" "$DATA$ONEQ" 755
  # the window server helper keeps the screen's buffers in step; it recognises them by this surface name
  mkdir -p "$DATA/Library/NullMoth" && printf 'CoreDisplay Scanout\n' > "$DATA/Library/NullMoth/amd-ringsync" || die "could not write the screen-buffer setting"
fi
for b in ${BUNDLES[@]+"${BUNDLES[@]}"}; do
  [ -n "$BRONZE_NEW" ] && [ "${b##*/}" = "$BRONZE" ] && b=$BRONZE_NEW
  put "$b" "$SYS/System/Library/Extensions/${b##*/}" 755; done
for b in ${GBUNDLES[@]+"${GBUNDLES[@]}"}; do put "$b" "$DATA/Library/GPUBundles/${b##*/}" 755; done
while IFS= read -r ip; do [ -n "$ip" ] && [ -f "$WORK/dscx$ip" ] && put "$WORK/dscx$ip" "$SYS$ip" 755; done <<< "$FROMCACHE"
if [ "$HOOKIT" = 1 ]; then put "$WORK/libAMDIL902.dylib" "$SYS/$IL" 755; put "$(psrc "$HOOK")" "$DATA$HOOK" 755; fi
# the copies an earlier install left where a user can replace them
for o in amdil_rtfix.dylib amd_onequeue.dylib rbdest.dylib; do rm -f "$DATA$OLDLIB/$o"; done
rmdir "$DATA$OLDLIB" 2>/dev/null || true
put "$P/Library/Extensions/NMXAudio.kext" "$DATA/Library/Extensions/NMXAudio.kext" 755
# the speaker choice and the wired-port address request are a Mac's: a PC keeps its own outputs and network setup
# They are placed under /Library/NullMoth/libexec, never /usr/local: netup runs as a root job and audsel in every user's
# session, and Intel Homebrew (or 1401's "Set up Homebrew") can give /usr/local to one user, who could then put their own
# program at the path. Copies an earlier package placed in /usr/local are taken away.
for f in audsel netup.sh; do
  [ $PC = 1 ] && continue; put "$P/usr/local/libexec/nullmoth/$f" "$DATA/Library/NullMoth/libexec/$f" 755
  rm -f "$DATA/usr/local/libexec/nullmoth/$f"; done
rmdir "$DATA/usr/local/libexec/nullmoth" 2>/dev/null || true
# The CPU-renderer helper (RB_DISABLE_GPU) is left out where the AMD shader fix goes in. With amdil_rtfix the AMD
# GPU path draws icons, the menu bar, System Settings and the Dock correctly, while the CPU renderer leaves the menu
# bar empty and widgets speckled (measured on a Mac Pro 6,1, macOS 27.2). A copy left by an earlier package is removed.
# Other graphics (built-in Intel) keep the helper until they are measured the same way.
for f in "$P"/Library/LaunchDaemons/*.plist "$P"/Library/LaunchAgents/*.plist; do
  [ $PC = 1 ] && case "${f##*/}" in com.nullmoth.audsel.plist|com.nullmoth.netup.plist) continue;; esac
  case "${f##*/}" in com.nullmoth.rbcpu.*) [ "$HOOKIT" = 1 ] && { rm -f "$DATA${f#"$P"}"; continue; };; esac
  put "$f" "$DATA${f#"$P"}" 644; done
# The one exception on AMD graphics: the desktop widget host draws its widgets with block-shaped garbage on the GPU
# renderer and correctly on the CPU one (measured on a Mac Pro 6,1, macOS 27.2: Calendar and Weather widgets). The
# interpreter reads /Library/NullMoth/a2x/env when a program starts ("<program name> NAME=VALUE"), so only that program
# gets the CPU renderer. Other lines already in the file are kept.
# With rbdest in, the widgets draw correctly on the GPU as well (all 31 blend modes match), so the line is removed instead.
if [ "$HOOKIT" = 1 ]; then
  ENVF="$DATA/Library/NullMoth/a2x/env"
  { [ -f "$ENVF" ] && grep -v '^NotificationCenter RB_DISABLE_GPU=' "$ENVF"
    [ "$BRONZEIT" = 1 ] || echo "NotificationCenter RB_DISABLE_GPU=1"; } > "$WORK/a2xenv" || die "could not write the program settings"
  mkdir -p "$DATA/Library/NullMoth/a2x" && put "$WORK/a2xenv" "$ENVF" 644
fi
# Icons drawn before the helpers were in (patchy edges, or a placeholder) are kept in three caches; they are rebuilt on
# first use, so they are removed when the helpers go in. Only these exact names are touched.
if [ "$BRONZEIT" = 1 ]; then
  rm -rf "$DATA/Library/Caches/com.apple.iconservices.store"
  for c in "$DATA"/private/var/folders/*/*/C/com.apple.iconservices "$DATA"/private/var/folders/*/*/C/com.apple.dock.iconcache; do
    [ -e "$c" ] && rm -rf "$c"; done
fi
put "$WORK/aux.kc" "$AUX" 644
# THE COLLECTION NEEDS A LOADER. macOS 27 loads an auxiliary collection through kernelmanagerd, which is one of the
# processes that does not run translated, so the NVIDIA and test packages place the kit's own loader and its launch
# job. This package placed the collection and nothing to load it, and every machine on Apple's own graphics drivers
# (AMD cards, Intel graphics, a real Mac's own) therefore started with none of them. The files and their content are
# the same as the other two packages place, so a machine that has both ends up with one loader.
# aux_place does the whole job and is the only copy of it: it keeps the kext-collection-management entitlement
  # through the re-signing (the kernel refuses a loadfilesetkc request without it and the collection then stays
  # unloaded for the whole boot) and refuses outright if the entitlement is gone. Signing it by hand here lost it.
aux_place "$SYS" "$DATA" "$LOADER" || die "${AUX_ERR:-the collection loader could not be placed}"
grep -qxF "$(rel "$DATA$(aux_bin_path)")" "$ADDED" || rel "$DATA$(aux_bin_path)" >> "$ADDED"
grep -qxF "$(rel "$SYS$(aux_job_path)")" "$ADDED" || rel "$SYS$(aux_job_path)" >> "$ADDED"
aux_retire_old "$SYS" 1
SKIP="$DATA/Library/NullMoth/bringup/explicit-load.skip"
[ -e "$SKIP" ] || { mkdir -p "${SKIP%/*}" && : > "$SKIP" && chmod 644 "$SKIP" \
  && { grep -qxF "$(rel "$SKIP")" "$ADDED" || rel "$SKIP" >> "$ADDED"; }; } \
  || die "could not make the loader's skip list"
say "placed the collection's loader and its launch job"
printf 'apple\n' > "$WORK/gp" && put "$WORK/gp" "$DATA/Library/NullMoth/bringup/graphics-path" 644
# An image given with --kdk (the one a dry run kept) goes where the next run looks for it, as a download would have.
if [ "$KDK_KIND" = image ] && [ "$KDK_DMG" != "${KDK_HOME:-}" ] && [ ! -e "$KDK_HOME" ]; then
  mkdir -p "${KDK_HOME%/*}" && cp -c "$KDK_DMG" "$KDK_HOME" ||   # a clone on APFS; the given file stays where it was
    { rm -f "$KDK_HOME"; say "note: the Kernel Debug Kit image could not be kept for a later run; that run downloads it again"; }
fi
say "installed; restart into macOS 27 to finish"
}
main "$@"
