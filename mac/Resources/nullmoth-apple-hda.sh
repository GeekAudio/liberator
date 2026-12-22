#!/bin/bash
# nullmoth-apple-hda.sh on|off|status - AppleHDA for macOS 26 (the AppleALC audio option), from this Mac's own Apple volume.
#
# Apple dropped AppleHDA from macOS 26. A Mac that still has an Apple-installed macOS 15 volume holds the kext, so it is
# copied from there: the volume must be one Apple has sealed (diskutil's Sealed state) and say macOS 15 or 26. A volume whose
# seal is broken (a root-patched system) is refused: its AppleHDA cannot be proven to be Apple's. Nothing on the source
# volume is touched. The copy goes to /Library/Extensions and the auxiliary kernel collection is rebuilt by Apple's kmutil;
# "off" removes exactly what "on" placed and rebuilds again. Needs System Integrity Protection reduced (the AppleALC option
# has always needed that), and the user approves the extension in System Settings.
# Nothing here replaces or overwrites a file that was already there.
set -u
MODE=${1:-}; [ $# -gt 0 ] && shift
VOLS=/Volumes; DATA=/; KMUTIL=/usr/bin/kmutil; DISKUTIL=/usr/sbin/diskutil; CSRUTIL=/usr/bin/csrutil; MAJOR=""; ROOTOK=0; AUDIO=""; IOREG=/usr/sbin/ioreg
FROMF=""   # a folder holding AppleHDA.kext that 1401 took from Apple's macOS 15 installer (python3 -m p1401.apple_fetch), used when no sealed volume has it
while case "${1:-}" in --audio-path) AUDIO=${2:-};; --from-folder) FROMF=${2:-};; *) false;; esac; do shift 2; done   # the audio path the user chose in 1401 (the app passes it)
# test-hook-begin
while [ $# -gt 0 ]; do case "$1" in
  --volumes) VOLS=$2; shift;; --data) DATA=$2; shift;; --kmutil) KMUTIL=$2; shift;; --diskutil) DISKUTIL=$2; shift;;
  --csrutil) CSRUTIL=$2; shift;; --macos-major) MAJOR=$2; shift;; --not-root) ROOTOK=1;; --ioreg) IOREG=$2; shift;; --audio-path) AUDIO=$2; shift;; --from-folder) FROMF=$2; shift;; *) echo "STOP unknown option $1"; echo "RESULT stop"; exit 2;; esac; shift; done
# test-hook-end
# ship: [ $# -eq 0 ] || { echo "STOP unknown option $1"; echo "RESULT stop"; exit 2; }
say() { echo "$*"; }
# >>> common.sh stopplain
stop() { echo "STOP $*"; echo "RESULT stop"; exit 1; }
# <<< common.sh stopplain
STATE="$DATA/Library/NullMoth/apple-hda"
DEST="$DATA/Library/Extensions/AppleHDA.kext"
EVID="$DATA/Library/NullMoth/golden-gate/apple-kmutil-failure.log"
case "$MODE" in on|off|status) ;; *) stop "usage: nullmoth-apple-hda.sh on|off|status";; esac
[ "$(id -u)" = 0 ] || [ "$ROOTOK" = 1 ] || stop "needs administrator rights. Nothing was changed"

evidence() {   # $1 = what stopped, $2 = kmutil's output file; bounded and without home folders, like the installer's
  mkdir -p "$(dirname "$EVID")" 2>/dev/null || return 0
  { echo "== $(date '+%Y-%m-%d %H:%M:%S') AppleHDA: $1"; tail -n 300 "$2" 2>/dev/null | sed -e 's#/Users/[^/ ]*#~#g' | tail -c 24000; echo; } >> "$EVID" 2>/dev/null
}
seal_of() {    # sealed | broken | unsealed | unknown, from diskutil's plist ("Sealed": Yes / No / Broken, or a boolean)
  local v; v=$("$DISKUTIL" info -plist "$1" 2>/dev/null | /usr/bin/plutil -extract Sealed raw -o - - 2>/dev/null) || { echo unknown; return; }
  case "$(echo "$v" | tr 'A-Z' 'a-z')" in yes|true) echo sealed;; broken) echo broken;; no|false) echo unsealed;; *) echo unknown;; esac
}

if [ "$MODE" = status ]; then
  if [ -f "$STATE/source.txt" ]; then echo "AppleHDA: on"; cat "$STATE/source.txt"; else echo "AppleHDA: off"; fi
  echo "RESULT ok"; exit 0
fi

if [ "$MODE" = off ]; then
  [ -f "$STATE/source.txt" ] || { echo "NOTE AppleHDA from Apple was not set up here; nothing to undo"; echo "RESULT unchanged"; exit 0; }
  echo "STEP removing the AppleHDA this tool placed"
  rm -rf "$DEST" "$STATE" || stop "could not remove $DEST"
  "$KMUTIL" install --update-all >/dev/null 2>&1 || echo "NOTE the kernel collection could not be rebuilt now; it is rebuilt at the next restart"
  echo "OK AppleHDA from Apple is off; the system is as it was before"
  echo "RESULT ok"; exit 0
fi

# on
[ -n "$MAJOR" ] || MAJOR=$(sw_vers -productVersion 2>/dev/null | cut -d. -f1)
[ "$MAJOR" = 26 ] || stop "AppleHDA from Apple is for macOS 26; this is macOS ${MAJOR:-unknown}. Nothing was changed"
[ "$AUDIO" = applealc ] || stop "AppleHDA from Apple is only for the AppleALC audio choice; the audio choice here is '${AUDIO:-not given}'. Nothing was changed"
# NMXAudio is our own working audio driver: a second driver on the same codec would fight it
[ -n "$("$IOREG" -rc NMXAudioDevice 2>/dev/null | grep -m1 NMXAudioDevice)" ] && stop "NMXAudio is loaded and working here; AppleHDA beside it would fight over the codec. Nothing was changed"
"$CSRUTIL" status 2>/dev/null | grep -qi "disabled" || stop "System Integrity Protection is on. The AppleALC option needs it reduced (csrutil in Recovery). Nothing was changed"
[ -e "$DEST" ] && [ ! -f "$STATE/source.txt" ] && stop "an AppleHDA.kext is already in /Library/Extensions and was not placed by this tool; it is left alone. Nothing was changed"
[ -f "$STATE/source.txt" ] && { echo "NOTE AppleHDA from Apple is already on"; cat "$STATE/source.txt"; echo "RESULT ok"; exit 0; }

echo "STEP looking for an Apple-sealed macOS 15 volume with AppleHDA"
BEST=""; BESTV=""
for v in "$VOLS"/*/; do
  v=${v%/}; n=$(basename "$v"); k="$v/System/Library/Extensions/AppleHDA.kext"
  [ -d "$k" ] || { echo "SKIP $n: no AppleHDA.kext"; continue; }
  ver=$(/usr/bin/plutil -extract ProductVersion raw -o - "$v/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null) || { echo "SKIP $n: no SystemVersion"; continue; }
  case "${ver%%.*}" in 15|26) ;; *) echo "SKIP $n: macOS $ver is not 15 or 26"; continue;; esac
  s=$(seal_of "$v")
  case "$s" in
    sealed) echo "FOUND $n: macOS $ver, sealed"
            if [ -z "$BEST" ] || [ "$(printf '%s\n%s\n' "$BESTV" "$ver" | sort -t. -k1,1n -k2,2n -k3,3n | tail -1)" = "$ver" ]; then BEST=$v; BESTV=$ver; fi;;
    broken) echo "SKIP $n: this volume's Apple seal is broken (modified system), so its AppleHDA can't be proven to be Apple's";;
    unsealed) echo "SKIP $n: the volume is not sealed";;
    *) echo "SKIP $n: the seal could not be read";;
  esac
done
if [ -z "$BEST" ] && [ -n "$FROMF" ]; then
  # No sealed volume: the copy 1401 took from Apple's own installer is used. It was checked there (Apple's signature, an
  # x86_64 slice); only its shape is checked again here.
  [ -f "$FROMF/AppleHDA.kext/Contents/Info.plist" ] && [ -d "$FROMF/AppleHDA.kext/Contents/MacOS" ] \
    || stop "the folder given with --from-folder holds no AppleHDA.kext. Nothing was changed"
  SRCK="$FROMF/AppleHDA.kext"; BESTV="Apple's macOS 15 installer"; BUILD=""; SRCNAME=installer; SEAL=none
  echo "FOUND $FROMF: AppleHDA taken from Apple's macOS 15 installer"
elif [ -z "$BEST" ]; then
  echo "NOTE no Apple-sealed macOS 15 volume with AppleHDA was found; using today's audio path (nothing was changed)"
  echo "RESULT unchanged"; exit 0
else
  SRCK="$BEST/System/Library/Extensions/AppleHDA.kext"; SRCNAME=$(basename "$BEST"); SEAL=sealed
  BUILD=$(/usr/bin/plutil -extract ProductBuildVersion raw -o - "$BEST/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)
fi
echo "STEP copying AppleHDA from $SRCNAME (macOS $BESTV $BUILD); the source is not changed"
mkdir -p "$DATA/Library/Extensions" "$STATE" || stop "could not make the folders. Nothing was changed"
/usr/bin/ditto "$SRCK" "$DEST" || { rm -rf "$DEST" "$STATE"; stop "could not copy AppleHDA. Nothing was changed"; }
chown -R root:wheel "$DEST" 2>/dev/null; chmod -R go-w "$DEST" 2>/dev/null
SIG=unsigned; /usr/bin/codesign -v -R="anchor apple" "$DEST" >/dev/null 2>&1 && SIG=signed
{ echo "source_volume=$SRCNAME"; echo "product_version=$BESTV"; echo "build=$BUILD"; echo "seal=$SEAL"
  echo "per_file_signature=$SIG"; echo "placed=$(date '+%Y-%m-%d %H:%M:%S')"; } > "$STATE/source.txt"

echo "STEP linking it into the kernel collection"
LOG=$(mktemp /private/var/tmp/apple-hda.XXXXXX) || { rm -rf "$DEST" "$STATE"; stop "no private work file. Nothing was changed"; }
trap 'rm -f "$LOG"' EXIT
rc=0; "$KMUTIL" install --update-all > "$LOG" 2>&1 || rc=$?
if [ "$rc" != 0 ]; then
  evidence "kmutil refused (exit $rc)" "$LOG"
  rm -rf "$DEST" "$STATE"
  stop "the kernel collection did not accept AppleHDA from macOS $BESTV on this macOS 26 (its plug-ins or dependencies do not resolve; kmutil's words are saved for the support log). Nothing was changed; the OCLP audio rollback route is unchanged"
fi
echo "OK AppleHDA from macOS $BESTV ($BUILD) is placed. Restart, then allow it in System Settings > Privacy & Security."
echo "OK to undo: nullmoth-setup.sh --apple-hda off"
echo "RESULT ok"
