#!/bin/bash
# Compile + link census for ath10k (Qualcomm QCA6174 / QCA9377 PCIe Wi-Fi, ISC licence) on the rtw89-style daemon runtime.
# PCIe only: the AHB, SDIO, USB, SNOC and QMI front ends are left out (printed with their reasons) and the ath/ common layer
# (main, regd, hw, key, DFS detectors) is included. Same overlay, controls and rules as wifi-census.sh: only ": error:" and
# "fatal error:" lines count, and a check that cannot run says UNKNOWN.
#
# usage (from <scratch>/b8-wifi-ath10k):  ath10k-census.sh <xkpi dir> <fb dir> <linux tree>
#   xkpi dir  = the rtw89-macos tree (Daemon/compat + Daemon/rt, LinuxKPI + mac80211 overlay), built with make all
#   fb dir    = the tree holding the FreeBSD-side headers the overlay needs; not used by the compile today, kept so the
#               argument order matches the other census scripts (it must exist, else the run stops)
#   linux tree = Linux v7.3 with drivers/net/wireless/ath
# Env: FULL_DIR=1 takes every ath10k file; EXCLUDE='regex' drops files; FINAL_ONLY=1 reuses earlier stubs.
set -u
XK=${1:?xkpi dir (rtw89-macos tree)}; FB=${2:?fb dir}; LX=${3:?linux tree}
[ -d "$FB" ] || { echo "UNKNOWN: fb dir $FB does not exist"; exit 2; }
[ -d "$LX/drivers/net/wireless/ath/ath10k" ] || { echo "UNKNOWN: no drivers/net/wireless/ath/ath10k in $LX"; exit 2; }
[ -d "$LX/drivers/net/wireless/ath" ] && ls "$LX"/drivers/net/wireless/ath/regd.c > /dev/null 2>&1 || { echo "UNKNOWN: ath common files (regd.c) missing in $LX"; exit 2; }
H=$(cd "$(dirname "$0")" && pwd)
echo "== ath10k compile census"; bash "$H/wifi-census.sh" "$XK" "$LX" ath10k; rc=$?
if [ $rc != 0 ]; then echo "UNKNOWN: compile census rc $rc"; exit $rc; fi
if [ -f "$XK/build/rtw89d" ] && [ -d "$XK/build/obj" ]; then
  echo "== ath10k link census"; bash "$H/wifi-link-census.sh" "$XK" "$LX" ath10k; exit $?
fi
echo "link census: UNKNOWN ($XK is not built: need build/obj and build/rtw89d; run make all there)"
