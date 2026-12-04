#!/bin/bash
# Compile + link census for ath11k (Qualcomm WCN6855 / QCNFA765, PCI 17cb:1103, BSD-3-Clause-Clear) on the rtw89-style daemon runtime.
# PCIe only. Besides the driver and the ath/ common layer it counts the MHI host core (drivers/bus/mhi/host) and the QMI helpers
# (drivers/soc/qcom/qmi_*.c) as extra files and reports them separately. AHB/SoC files and Makefile-conditional files the port cannot
# build are left out with their reasons (printed). Same rules as ath10k-census.sh: only ": error:" / "fatal error:" count; a check
# that cannot run says UNKNOWN.
#
# usage (from <scratch>/b8-wifi-ath11k):  ath11k-census.sh <xkpi dir (rtw89-macos tree)> <fb dir> <linux 7.3 tree>
set -u
XK=${1:?xkpi dir (rtw89-macos tree)}; FB=${2:?fb dir}; LX=${3:?linux tree}
[ -d "$FB" ] || { echo "UNKNOWN: fb dir $FB does not exist"; exit 2; }
[ -d "$LX/drivers/net/wireless/ath/ath11k" ] && [ -f "$LX/drivers/net/wireless/ath/regd.c" ] || { echo "UNKNOWN: ath11k or the ath common files missing in $LX"; exit 2; }
H=$(cd "$(dirname "$0")" && pwd)
echo "== ath11k compile census"; bash "$H/wifi-census.sh" "$XK" "$LX" ath11k; rc=$?
if [ $rc != 0 ]; then echo "UNKNOWN: compile census rc $rc"; exit $rc; fi
if [ -f "$XK/build/rtw89d" ] && [ -d "$XK/build/obj" ]; then
  echo "== ath11k link census"; bash "$H/wifi-link-census.sh" "$XK" "$LX" ath11k; exit $?
fi
echo "link census: UNKNOWN ($XK is not built: need build/obj and build/rtw89d; run make all there)"
