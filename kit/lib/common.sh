#!/bin/bash
# common.sh - the shell helpers the installers share. This file is the one source. Each installer ships as a
# self-contained package (its own folder, hashed on its own), so a script that uses a helper carries a verbatim copy of
# the block it needs between the two marker lines
#     # >>> common.sh <block>
#     # <<< common.sh <block>
# and tests/test_common_sh.py fails when a copy differs from the block below. Edit here, then run
# `python3 tools/build/sync_common_sh.py` to refresh the copies.
#
# Error policy: no `set -e`. Every step checks its own result, because several steps rely on a non-zero exit.
# Callers run with `set -u -o pipefail`-compatible code: nothing here reads an unset variable.

# >>> common.sh progress
step() { echo "STEP $*"; }
ok()   { echo "OK   $*"; }
note() { echo "NOTE $*"; }
# A refusal that is the running macOS's doing (a system tool is missing or cannot do what is needed) ends with code 3
# and one line starting "SYSTEM:".
system_stop() { echo "SYSTEM: $*"; echo "RESULT system"; exit 3; }
# <<< common.sh progress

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

# >>> common.sh deadline
# wait_until SECONDS CMD...: run CMD every second until it succeeds (return 0) or SECONDS have passed (return 1).
wait_until() {
  local limit=$1 end; shift
  end=$((SECONDS + limit))
  while ! "$@"; do
    [ "$SECONDS" -lt "$end" ] || return 1
    sleep 1
  done
}
# <<< common.sh deadline

# >>> common.sh work
# mk_work: one private working folder per run (mode 0700) under /private/var/tmp, removed on exit, interrupt or
# termination. Sets NM_WORK and returns; call it once. Callers use sub-paths of $NM_WORK instead of their own mktemp.
# A script with its own cleanup() calls nm_cleanup_work from it.
mk_work() {
  [ -n "${NM_WORK:-}" ] && return 0
  NM_WORK=$(mktemp -d /private/var/tmp/nullmoth.XXXXXX 2>/dev/null || mktemp -d /tmp/nullmoth.XXXXXX) || return 1   # /tmp where the first is missing (Recovery)
  chmod 700 "$NM_WORK"
  trap nm_cleanup_work EXIT
  trap 'nm_cleanup_work; exit 130' INT
  trap 'nm_cleanup_work; exit 143' TERM
}
nm_cleanup_work() { [ -n "${NM_WORK:-}" ] && [ -d "$NM_WORK" ] && rm -rf "$NM_WORK"; NM_WORK=; return 0; }
# <<< common.sh work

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

# Progress lines for the app: a background watcher prints PROGRESS while a long step runs.
# >>> common.sh pgwatch
pg() { echo "PROGRESS $1 $2 $3 $4"; }
pg_now() {  # <kind> <what>: bytes so far. file: a growing file; tree: a folder; used: a mounted volume; dd: a dd's own count
  case "$1" in
    file) stat -f %z "$2" 2>/dev/null || echo 0;;
    tree) du -sk "$2" 2>/dev/null | awk '{print $1 * 1024}';;
    used) df -k "$2" 2>/dev/null | awk 'NR==2 {print $3 * 1024}';;
    dd)   kill -INFO "$(cat "$2.pid" 2>/dev/null)" 2>/dev/null; sleep 0.3; awk '/bytes transferred/ {v=$1} END {print v + 0}' "$2" 2>/dev/null;;
  esac
}
pg_watch() {  # <phase> <total bytes> <kind> <what> [<bytes to take off> [<percent already said>]]
  local phase=$1 total=$2 kind=$3 what=$4 base=${5:-0} from=${6:-}
  [ -n "$from" ] || { pg "$phase" 0 0 "$total"; from=0; }
  ( last=$from
    while sleep 2; do
      now=$(pg_now "$kind" "$what"); now=$(( ${now:-0} - base )); [ "$now" -ge 0 ] || now=0
      pct=$(( total > 0 ? now * 100 / total : 0 )); [ "$pct" -le 99 ] || pct=99
      [ "$pct" -le "$last" ] || { echo "PROGRESS $phase $pct $now $total"; last=$pct; }
    done ) &
  PG_WATCH=$!
}
# The watcher is stopped with KILL, which it cannot ignore or outlive: a plain kill could leave it running, and
# the wait below would then wait for ever.
pg_stop() { [ -z "$PG_WATCH" ] || { kill -KILL "$PG_WATCH" 2>/dev/null; wait "$PG_WATCH" 2>/dev/null; PG_WATCH=""; }; }
pg_end() { pg_stop; pg "$1" 100 "$2" "$2"; }
# <<< common.sh pgwatch

# Free space of a volume in GB.
# >>> common.sh freegb
free_gb() { df -g "$1" 2>/dev/null | awk 'NR==2 {print $4}'; }
# <<< common.sh freegb

# Output and stop for the driver packages.
# >>> common.sh kitsay
say() { echo "  $*"; }
die() { echo "STOP $*"; exit 1; }
# <<< common.sh kitsay

# Stop after logging (the caller's say() writes the log).
# >>> common.sh kitdie
die() { say "STOP: $*"; exit 1; }
# <<< common.sh kitdie

# Paths an installer may write (system folders it owns).
# >>> common.sh ownpath
r() { case "$1" in /Library|/usr/local|/private/var|/Users|/Library/*|/usr/local/*|/private/var/*|/Users/*) printf '%s' "$DATA$1";; *) printf '%s' "$SYS$1";; esac; }
# <<< common.sh ownpath

# Stop with the RESULT line the app reads.
# >>> common.sh stopplain
stop() { echo "STOP $*"; echo "RESULT stop"; exit 1; }
# <<< common.sh stopplain

# Stop with the RESULT line the app reads, after the caller's cleanup().
# >>> common.sh stopclean
stop() { echo "STOP $*"; cleanup; echo "RESULT stop"; exit 1; }
# <<< common.sh stopclean

# Timestamped line into the boot helper's own log.
# >>> common.sh logsay
say() { echo "$(date '+%F %T') $*" >> "$LOG"; }
# <<< common.sh logsay

# The experimental Maxwell/Pascal driver for macOS 27: NVIDIA's 387 resource manager behind NullMoth's bridge
# (NVRMLegacy), shipped as its own prelinked auxiliary collection. Used by the driver package and by Golden Gate.
# >>> common.sh legacynv
# legacynv_pick <asked for: 1 or anything else> <NVIDIA device ids, four hex digits each...>: prints "legacy", or
# "standard: <why>". The Maxwell/Pascal collection is chosen only when the user asked for it, a Maxwell or Pascal card is
# present (device id 1340-1d7f, the bridge's own range), and no card the standard driver takes (1e00 and up) is in the
# machine too: the two resource managers are never put together. Kepler (below 1340) and Volta (1d80-1dff) never count.
legacynv_pick() {
  local opt=$1 id n lg="" std=""; shift
  for id in "$@"; do
    printf '%s' "$id" | grep -Eq '^[0-9A-Fa-f]{4}$' || continue
    n=$((16#$id))
    if [ "$n" -ge $((16#1340)) ] && [ "$n" -lt $((16#1d80)) ]; then lg=${lg:-$id}
    elif [ "$n" -ge $((16#1e00)) ]; then std=${std:-$id}; fi
  done
  if [ -z "$lg" ]; then echo "standard: no Maxwell or Pascal card"
  elif [ "$opt" != 1 ]; then echo "standard: the Maxwell/Pascal card $lg is here and its experimental driver was not asked for"
  elif [ -n "$std" ]; then echo "standard: the card $std that the standard driver takes is in this machine too, and the Maxwell/Pascal driver is never combined with it"
  else echo legacy; fi
}
# legacynv_ids: the device ids of the NVIDIA cards on the PCI bus, upper-case, one per line
legacynv_ids() {
  ioreg -c IOPCIDevice -r -d 1 -l -w 0 2>/dev/null | awk '
    function flush() { if (v == "de100000" && d != "") print toupper(substr(d, 3, 2) substr(d, 1, 2)); v = ""; d = "" }
    /\+-o / { flush() }
    /"vendor-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); v = s }
    /"device-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); d = s }
    END { flush() }'
}
# <<< common.sh legacynv
# >>> common.sh keplernv
# keplernv_pick <NVIDIA device ids, four hex digits each...>: prints "kepler" when Apple's own Kepler driver may have this
# machine's NVIDIA graphics, or "no: <why>". Kepler is device id 0fc0-103f, 1180-11ff or 1280-12bf: in the PCI ID
# Repository's list (upstream/Hardware-Sniffer/Scripts/datasets/pci.ids) every display id in those ranges is a GK chip
# and no other chip is, and the GK ids outside them are HDMI audio functions and engineering samples. Apple's driver
# matches every NVIDIA display device, so a newer card (1340 and up) beside it keeps its own route and the Kepler one is
# not taken. Older ids (Fermi and before) are not Kepler and count neither way.
keplernv_pick() {
  local id n kp="" nw=""
  for id in "$@"; do
    printf '%s' "$id" | grep -Eq '^[0-9A-Fa-f]{4}$' || continue
    n=$((16#$id))
    if { [ "$n" -ge $((16#0fc0)) ] && [ "$n" -le $((16#103f)) ]; } || { [ "$n" -ge $((16#1180)) ] && [ "$n" -le $((16#11ff)) ]; } \
       || { [ "$n" -ge $((16#1280)) ] && [ "$n" -le $((16#12bf)) ]; }; then kp=${kp:-$id}
    elif [ "$n" -ge $((16#1340)) ]; then nw=${nw:-$id}; fi
  done
  if [ -z "$kp" ]; then echo "no: no Kepler card"
  elif [ -n "$nw" ]; then echo "no: the newer NVIDIA card $nw is in this machine too and keeps its own route (Apple's Kepler driver would take every NVIDIA card)"
  else echo kepler; fi
}
# <<< common.sh keplernv
