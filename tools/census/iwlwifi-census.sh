#!/bin/bash
# Compile + link census for iwlwifi (Intel PCIe Wi-Fi) on the rtw89 daemon runtime, one run per op mode: mvm (AX200/AX201/AX210/AX211 and the 7000/8000/9000
# parts) and mld (BE200/BE201 and later), the shared core counted in both. Also checks every file's SPDX line: only exactly "GPL-2.0 OR BSD-3-Clause" may ship.
#
# usage (from <scratch>/b8-wifi-iwlwifi):  iwlwifi-census.sh <xkpi dir (rtw89-macos tree)> <fb dir> <linux 7.3 tree>
set -u
XK=${1:?xkpi dir (rtw89-macos tree)}; FB=${2:?fb dir}; LX=${3:?linux tree}
[ -d "$FB" ] || { echo "UNKNOWN: fb dir $FB does not exist"; exit 2; }
[ -f "$LX/drivers/net/wireless/intel/iwlwifi/iwl-drv.c" ] || { echo "UNKNOWN: iwlwifi missing in $LX"; exit 2; }
START=$PWD
H=$(cd "$(dirname "$0")" && pwd)
for g in mvm mld; do
  case "$START" in */scratch/b8-wifi*) ;; *) echo "UNKNOWN: $START is not under scratch/b8-wifi*"; exit 2;; esac
  mkdir -p "$START/$g"; cd "$START/$g" || exit 2
  echo "== iwlwifi $g compile census"; bash "$H/wifi-census.sh" "$XK" "$LX" iwl-$g; rc=$?
  [ $rc = 0 ] || { echo "UNKNOWN: compile census rc $rc"; exit $rc; }
  if [ -f "$XK/build/rtw89d" ] && [ -d "$XK/build/obj" ]; then echo "== iwlwifi $g link census"; bash "$H/wifi-link-census.sh" "$XK" "$LX" iwl-$g
  else echo "link census: UNKNOWN ($XK is not built: need build/obj and build/rtw89d; run make all there)"; fi
done
