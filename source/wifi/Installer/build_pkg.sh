#!/bin/bash
#
# build_pkg.sh
# RTW89 for macOS
#
# Assembles the installer payload from the build products and produces a product archive with the
# welcome, license and conclusion pages. Usage: build_pkg.sh <version> <build directory>
#
# Copyright (c) 2026 NullMoth Systems. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
#
set -euo pipefail
VERSION=${1:?version}
BUILD=${2:?build directory}
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/.." && pwd)
STAGE="$BUILD/pkgroot"
SUPPORT="$STAGE/Library/Application Support/RTW89"

rm -rf "$STAGE" "$BUILD/component.pkg"
mkdir -p "$SUPPORT/Firmware" "$SUPPORT/Kexts" "$STAGE/Library/LaunchDaemons" "$STAGE/var/log"
cp "$BUILD/rtw89d" "$SUPPORT/rtw89d"
cp -R "$TOP/Firmware/rtw89" "$SUPPORT/Firmware/rtw89"
cp "$TOP/Firmware/LICENCE.rtlwifi_firmware.txt" "$SUPPORT/Firmware/"
cp -R "$BUILD/RTW89Bridge.kext" "$BUILD/RTW89Legacy.kext" "$SUPPORT/Kexts/"
cp "$HERE/uninstall.sh" "$SUPPORT/uninstall.sh"
cp "$TOP/LICENSE" "$TOP/NOTICE.md" "$SUPPORT/"
cp "$HERE/com.nullmoth.rtw89d.plist" "$STAGE/Library/LaunchDaemons/"

pkgbuild --root "$STAGE" --identifier com.nullmoth.pkg.rtw89 --version "$VERSION" \
    --scripts "$HERE/scripts" --install-location / "$BUILD/component.pkg"
productbuild --distribution "$HERE/Distribution.xml" --resources "$HERE/Resources" \
    --package-path "$BUILD" "$BUILD/RTW89-macOS-$VERSION.pkg"
rm -f "$BUILD/component.pkg"
echo "$BUILD/RTW89-macOS-$VERSION.pkg"
