#!/bin/bash
# Builds auxkcload for x86_64 (macOS 15 deployment target), signs it ad hoc
# with the one entitlement the kernel checks, and runs the selftest.
set -euo pipefail
cd "$(dirname "$0")"
SDK=$(xcrun --sdk macosx --show-sdk-path)
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -isysroot "$SDK" -O2 -Wall -Wextra -Werror \
  -Wno-unused-parameter -o auxkcload auxkcload.c -framework CoreFoundation -framework IOKit
codesign -f -s - -i com.apple.kernelmanagement.auxkcload --entitlements auxkcload.entitlements auxkcload
plutil -lint com.apple.kernelmanagement.auxkcload.plist auxkcload.entitlements
codesign -d --entitlements - auxkcload 2>&1 | grep -c kext-collection-management
lipo -archs auxkcload
# The private entitlement makes AMFI kill the binary on any Mac that enforces
# entitlement restrictions (Killed: 9). The selftest
# therefore runs on a byte-identical copy signed WITHOUT the entitlement.
cp auxkcload auxkcload-selftest && codesign -f -s - auxkcload-selftest
arch -x86_64 ./auxkcload-selftest --selftest "${1:-}"
rm -f auxkcload-selftest
md5 -r auxkcload com.apple.kernelmanagement.auxkcload.plist
