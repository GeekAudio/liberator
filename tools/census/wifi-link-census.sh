#!/bin/bash
# Link census for a Wi-Fi driver (mt7921/mt7925/ath*) against the rtw89 daemon's runtime: compile every source to an object (wifi-census.sh with
# OBJ_OUT, same flags, stubs in place), list the undefined symbols, and diff them against what the daemon provides: the symbols defined by the built
# runtime objects (<rtw89 tree>/build/obj: Daemon/rt, the Linux rtw89 driver) + what the built daemon binary imports (<rtw89 tree>/build/rtw89d, i.e.
# libSystem) + every symbol the macOS SDK text stubs export (libc functions the daemon does not call yet, e.g. strcasecmp). Missing symbols are printed grouped by subsystem. Controls: a planted undefined symbol is reported, a provided one is not.
# The rtw89 tree must be built (make all) so that build/obj and build/rtw89d exist.
#
# usage (from <scratch>/b8-wifi-<driver>):   wifi-link-census.sh <rtw89-macos tree> <linux tree> <driver>
set -u
RT=${1:?rtw89-macos tree (built)}; LX=${2:?linux tree}; DRV=${3:?driver}
[ -d "$RT/build/obj" ] && [ -f "$RT/build/rtw89d" ] || { echo "$RT is not built (need build/obj and build/rtw89d): run make all there first"; exit 2; }
SDK=$(ls -d /Library/Developer/CommandLineTools/SDKs/MacOSX15*.sdk 2>/dev/null | head -1); [ -n "$SDK" ] || SDK=$(xcrun --sdk macosx --show-sdk-path)
H=$(cd "$(dirname "$0")" && pwd); W=$PWD
OBJ_OUT=$W/objs bash "$H/wifi-census.sh" "$RT" "$LX" "$DRV" > census-for-link.log 2>&1; rc=$?
grep -E "FINAL PASS|^objects:|control" census-for-link.log | head -8
[ $rc = 0 ] || { echo "the compile census did not finish (rc $rc); see $W/census-for-link.log"; exit $rc; }
python3 "$H/link-census.py" --selftest > /dev/null || { echo "link-census.py selftest failed"; exit 2; }
python3 "$H/link-census.py" --objs "$W/objs" --mode wifi --provide "$RT/build/obj" --imports "$RT/build/rtw89d" --tbd "$SDK/usr/lib" --out "$W/link-out"
