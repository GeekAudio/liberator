#!/bin/bash
#
# uninstall.sh
# RTW89 for macOS
#
# Removes rtw89d, its firmware and its LaunchDaemon. Remove RTW89Bridge.kext and RTW89Legacy.kext
# from your OpenCore EFI and config.plist separately.
#
# Copyright (c) 2026 NullMoth Systems. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
#
if [ "$(id -u)" -ne 0 ]; then
	echo "uninstall.sh must be run with sudo." >&2
	exit 1
fi
/bin/launchctl bootout system/com.nullmoth.rtw89d 2>/dev/null
/bin/rm -f /Library/LaunchDaemons/com.nullmoth.rtw89d.plist
/bin/rm -rf "/Library/Application Support/RTW89"
/usr/sbin/pkgutil --forget com.nullmoth.pkg.rtw89 >/dev/null 2>&1
echo "RTW89 for macOS has been removed. Remove the two kernel extensions from OpenCore and restart."
