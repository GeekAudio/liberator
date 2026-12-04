#!/bin/bash
# kc-link-check.sh --rtc <built NMXRTC.kext> [--plan] [--from-tahoe [--v27 <27 system volume> --d27 <27 data volume>]]
# LINK-ONLY check for a PC booted in macOS 27: can the aux kernel collection of this PC, with NMXRTC added, be linked against the
# kernel and the boot and system collections this macOS really boots? It reads those files, copies them under /var/tmp/nmx-kclink,
# runs kmutil create there, and reports. It installs nothing: it never writes to /Library/KernelCollections, never touches Preboot,
# nvram, bless or the boot volume, and it loads nothing. Run it with sudo (kmutil wants root-owned kexts, made inside the work folder).
#   sudo bash kc-link-check.sh --rtc <folder>/NMXRTC.kext
#   bash kc-link-check.sh --rtc <folder>/NMXRTC.kext --plan      shows what would be read; writes nothing, runs no kmutil
#   --from-tahoe: booted in macOS 26 (Tahoe) on the same Intel PC. Liberator's 27 makes kmutil believe the host is Apple silicon, so
#   inside 27 kmutil refuses to build x86_64 collections at all (rc 31, "unsupported arch"); from Tahoe it can. The 27 volumes must
#   already be mounted (this script mounts nothing): found by the SystemVersion 27.x under /Volumes (name them with --v27/--d27). It reads 27's Preboot
#   collections (through this macOS's Preboot, same container), 27's kernel and 27's /Library; it writes only under the work folder.
# Exit: 0 linked and NMXRTC is inside; 1 the link or the content failed; 2 cannot run here (missing input) or the answer is UNKNOWN
# (kmutil cannot build x86_64 collections on this host); the script says why.
# Test hooks (tests/test_kc_link_check.py only): NMX_KCLINK_TEST=<work folder> with NMX_KCLINK_ROOT=<fake system root>, NMX_KCLINK_KMUTIL, NMX_KCLINK_LIPO.
set -u
W=/var/tmp/nmx-kclink
ROOT=
KMUTIL=/usr/bin/kmutil
LIPO=/usr/bin/lipo
if [ -n "${NMX_KCLINK_TEST:-}" ]; then W=$NMX_KCLINK_TEST; ROOT=${NMX_KCLINK_ROOT:-}; KMUTIL=${NMX_KCLINK_KMUTIL:-kmutil}; LIPO=${NMX_KCLINK_LIPO:-lipo}; fi
RTC=; PLAN=0; TAHOE=0; V27=; D27=
while [ $# -gt 0 ]; do case "$1" in
  --rtc) RTC=${2:-}; shift 2;; --plan) PLAN=1; shift;; --from-tahoe) TAHOE=1; shift;;
  --v27) V27=${2:-}; shift 2;; --d27) D27=${2:-}; shift 2;;
  *) echo "STOP: unknown option $1"; exit 2;; esac; done
say() { printf '%s\n' "$*"; }
stop() { say "STOP: $*"; exit 2; }
sha() { /usr/bin/shasum -a 256 "$1" 2>/dev/null | cut -c1-16; }

[ -n "$RTC" ] && [ -f "$RTC/Contents/MacOS/NMXRTC" ] && [ -f "$RTC/Contents/Info.plist" ] || stop "--rtc needs a built NMXRTC.kext (Contents/MacOS/NMXRTC and Contents/Info.plist)"
RTCID=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$RTC/Contents/Info.plist" 2>/dev/null)
[ "$RTCID" = com.nullmoth.NMXRTC ] || stop "$RTC has bundle id '$RTCID', not com.nullmoth.NMXRTC"
if [ -z "${NMX_KCLINK_TEST:-}" ]; then
  if [ $TAHOE = 1 ]; then
    [ "$(sw_vers -productVersion | cut -d. -f1)" -lt 27 ] || stop "--from-tahoe is for a PC booted in macOS 26 or older, this one is in $(sw_vers -productVersion)"
  else
    [ "$(sw_vers -productVersion | cut -d. -f1)" = 27 ] || stop "this PC is booted in macOS $(sw_vers -productVersion), not 27 (from Tahoe use --from-tahoe)"
  fi
  [ "$(id -u)" = 0 ] || [ $PLAN = 1 ] || stop "run it with sudo (the kexts it links are made root-owned inside $W)"
fi

# 1. The collections and the kernel the running 27 boots, found read-only. Preboot's boot folder is what the boot loader reads;
#    the system volume's copy is the one the maker writes first; both are looked at and a difference is said.
PREBOOT=$ROOT/System/Volumes/Preboot
if [ $TAHOE = 1 ]; then
  if [ -z "$V27" ]; then   # not named: the mounted volume whose SystemVersion says 27 (this PC's is called m27)
    for c in "$ROOT"/Volumes/*; do
      [ "$(/usr/libexec/PlistBuddy -c 'Print :ProductVersion' "$c/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null | cut -d. -f1)" = 27 ] && { V27=$c; break; }
    done
    [ -n "$V27" ] || stop "no mounted volume under /Volumes holds macOS 27 (SystemVersion 27.x); have it mounted read-only and name it with --v27"
  fi
  [ -n "$D27" ] || D27="$V27 - Data"
  SYSR=$V27; DATAR=$D27; GRPVOL=$V27
  [ -d "$SYSR/System/Library" ] || stop "the macOS 27 system volume is not mounted at $SYSR (mount it read-only first; this script mounts nothing)"
  [ -d "$DATAR/Library" ] || stop "the macOS 27 data volume is not mounted at $DATAR"
else
  SYSR=$ROOT; DATAR=$ROOT; GRPVOL=/
fi
GRP=${NMX_KCLINK_GROUP:-$(/usr/sbin/diskutil info -plist "$GRPVOL" 2>/dev/null | /usr/bin/plutil -extract APFSVolumeGroupID raw -o - - 2>/dev/null)}
SYSKC=$SYSR/System/Library/KernelCollections
BOOTKC=
if [ -n "$GRP" ]; then
  for d in "$PREBOOT/$GRP/boot/System/Library/KernelCollections" "$PREBOOT/$GRP"/boot/*/System/Library/KernelCollections; do
    [ -f "$d/BootKernelExtensions.kc" ] && [ -f "$d/SystemKernelExtensions.kc" ] && { BOOTKC=$d; break; }
  done
fi
if [ -n "$BOOTKC" ]; then SRC=$BOOTKC; SRCNAME="Preboot boot folder"; else SRC=$SYSKC; SRCNAME="system volume (Preboot's boot folder was not found)"; fi
for k in BootKernelExtensions.kc SystemKernelExtensions.kc; do [ -f "$SRC/$k" ] || stop "no $SRC/$k"; done
KERNEL=$SYSR/System/Library/Kernels/kernel
[ -f "$KERNEL" ] || stop "no kernel at $KERNEL"
# The host's own name says nothing here (Liberator's 27 reports a Mac model and an Apple CPU brand): the kernel file is what matters.
"$LIPO" -archs "$KERNEL" 2>/dev/null | /usr/bin/grep -qw x86_64 || stop "the kernel at $KERNEL is not an x86_64 kernel ($("$LIPO" -archs "$KERNEL" 2>&1 | head -n 1)); this checks an Intel macOS 27"
say "collections read from the $SRCNAME: $SRC"
for k in BootKernelExtensions.kc SystemKernelExtensions.kc; do
  say "  $k $(sha "$SRC/$k")"
  [ -f "$SYSKC/$k" ] && [ "$SRC" != "$SYSKC" ] && { cmp -s "$SRC/$k" "$SYSKC/$k" && say "    same as the system volume's copy" || say "    DIFFERS from the system volume's copy $(sha "$SYSKC/$k")"; }
done
say "  kernel $(sha "$KERNEL")"

# kmutil believes this host is arm64e, so every call names the architecture. `inspect` of one collection can still print the boot and
# system collections' ids as well, so only the auxiliary section is read (when the output has section headers), and a set that is far
# too large to be an aux collection stops the run instead of putting the whole boot and system set into -b.
aux_ids() {
  "$KMUTIL" inspect -a x86_64 -A "$1" 2>/dev/null | /usr/bin/awk '
    { l = tolower($0) }
    l ~ /(boot|system|auxiliary|pageable)[a-z ]*kernel[a-z ]*(collection|extensions)/ && l !~ /^[ \t]*(com|org|net)\./ { sec = (l ~ /auxiliary/); seen = 1; next }
    { if (!seen || sec) print }' | /usr/bin/grep -oE '\b(com|org|net)\.[A-Za-z0-9_.-]+' | /usr/bin/sort -u
}

# 2. The PC's current aux kext set: the bundle ids inside its installed auxiliary collection (or NMX_KCLINK_IDS to name them).
AUXKC=$DATAR/Library/KernelCollections/AuxiliaryKernelExtensions.kc
IDS=${NMX_KCLINK_IDS:-}
if [ -z "$IDS" ] && [ -f "$AUXKC" ]; then
  IDS=$(aux_ids "$AUXKC" | /usr/bin/tr '\n' ' ')
fi
[ -n "$IDS" ] || stop "could not read the bundle ids of this PC's aux collection ($AUXKC); name them in NMX_KCLINK_IDS"
[ "$(printf '%s\n' $IDS | /usr/bin/wc -l | /usr/bin/tr -d ' ')" -le "${NMX_KCLINK_MAXIDS:-40}" ] || stop "$(printf '%s\n' $IDS | /usr/bin/wc -l | /usr/bin/tr -d ' ') ids read from $AUXKC: that is more than an aux collection holds, so the boot or system set was probably included; name the right ones in NMX_KCLINK_IDS"
IDS=$(printf '%s\n' $IDS $RTCID | /usr/bin/sort -u | /usr/bin/tr '\n' ' ')
say "aux kext set to link (current ids + NMXRTC): $IDS"
if [ $PLAN = 1 ]; then say "plan only: nothing copied, no kmutil run; the work folder would be $W"; exit 0; fi

# 3. Everything below writes only under $W.
case "$W" in /var/tmp/nmx-kclink|/tmp/*|/private/tmp/*|/var/folders/*|/private/var/folders/*) ;; *) stop "refusing a work folder outside the temp areas: $W";; esac
/bin/rm -rf "$W" && /bin/mkdir -p "$W/kc" "$W/repo" "$W/out" || stop "cannot make $W"
for k in BootKernelExtensions.kc SystemKernelExtensions.kc; do /bin/cp "$SRC/$k" "$W/kc/$k" || stop "cannot copy $k"; done
/bin/cp "$KERNEL" "$W/kc/kernel" || stop "cannot copy the kernel"
# the third-party kexts of this PC that are in the set come from its /Library/Extensions; Apple's come from the system
for k in "$DATAR"/Library/Extensions/*.kext; do
  [ -f "$k/Contents/Info.plist" ] || continue
  id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$k/Contents/Info.plist" 2>/dev/null)
  [ "$id" != "$RTCID" ] || continue
  case " $IDS" in *" $id "*) /bin/cp -R "$k" "$W/repo/" || stop "cannot copy $k";; esac
done
/bin/cp -R "$RTC" "$W/repo/NMXRTC.kext" || stop "cannot copy NMXRTC"
if [ -z "${NMX_KCLINK_TEST:-}" ]; then
  /usr/sbin/chown -R root:wheel "$W/repo" && /bin/chmod -R go-w "$W/repo" || stop "could not make the kexts root-owned inside $W"
fi
B=(); for id in $IDS; do B+=(-b "$id"); done
BARG=()
if [ $TAHOE = 1 ]; then   # linking 27's collections from Tahoe: name 27's build, as link-aux-kc.sh does
  BUILD27=$(/usr/libexec/PlistBuddy -c 'Print :ProductBuildVersion' "$SYSR/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)
  [ -n "$BUILD27" ] && BARG=(--build "$BUILD27") && say "27's build: $BUILD27"
fi
say "linking: kmutil create -n aux -a x86_64 (log $W/kmutil.log)"
"$KMUTIL" create -n aux -a x86_64 ${BARG[@]+"${BARG[@]}"} --allow-missing-kdk -z --no-authentication --kernel "$W/kc/kernel" \
  -B "$W/kc/BootKernelExtensions.kc" -S "$W/kc/SystemKernelExtensions.kc" --repository "$W/repo" -x "${B[@]}" -A "$W/out/aux.kc" >"$W/kmutil.log" 2>&1
rc=$?
say "kmutil rc $rc"
if [ "$rc" != 0 ] && /usr/bin/grep -Eqi 'unsupported arch|unsupported collection kind' "$W/kmutil.log"; then
  /usr/bin/tail -n 5 "$W/kmutil.log"
  say "log: $W/kmutil.log"
  say "KC LINK CHECK: UNKNOWN - kmutil on this host cannot build x86_64 collections (it believes the host is Apple silicon), so this says nothing about the kexts."
  say "  Run it from Tahoe on the same PC (--from-tahoe), or from any Intel macOS 26."
  say "wrote only under $W; installed nothing"
  exit 2
fi
inside=; n=0; have=0
if [ -s "$W/out/aux.kc" ]; then
  inside=$(aux_ids "$W/out/aux.kc")
  for id in $IDS; do n=$((n+1)); printf '%s\n' "$inside" | /usr/bin/grep -Fq "$id" && have=$((have+1)) || say "  not inside: $id"; done
  say "linked collection $(sha "$W/out/aux.kc"), $have of $n ids inside"
else
  say "no collection was written"; /usr/bin/tail -n 15 "$W/kmutil.log"
fi
if printf '%s\n' "$inside" | /usr/bin/grep -Fq "$RTCID"; then say "com.nullmoth.NMXRTC inside: yes"; RTCIN=1; else say "com.nullmoth.NMXRTC inside: NO"; RTCIN=0; fi
say "log: $W/kmutil.log"
say "wrote only under $W; installed nothing"
[ "$rc" = 0 ] && [ "$RTCIN" = 1 ] && [ "$have" = "$n" ] && { say "KC LINK CHECK: PASS"; exit 0; }
say "KC LINK CHECK: FAIL"; exit 1
