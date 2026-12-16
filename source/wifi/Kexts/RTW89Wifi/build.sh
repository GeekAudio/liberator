#!/bin/bash
# build.sh <out dir>: compile and link RTW89Wifi.kext for x86_64 macOS 27 with the public macOS 27 SDK only.
# SDK, CC and CXX may be given in the environment.
set -euo pipefail
OUT=${1:-build}; mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
cd "$(dirname "$0")"
SDK=${SDK:-$(xcrun --sdk macosx --show-sdk-path)}
CC=${CC:-xcrun clang}; CXX=${CXX:-xcrun clang++}
KH=$SDK/System/Library/Frameworks/Kernel.framework/Headers
CF="-arch x86_64 -mkernel -fno-builtin -fno-rtti -fno-exceptions -Wall -Wno-deprecated-declarations -Wno-overloaded-virtual -Wno-zero-length-array -nostdinc -I$KH -I. -DKERNEL -mmacosx-version-min=27.0 -O2 ${EXTRA_CFLAGS:-}"
mkdir -p "$OUT/obj" "$OUT/RTW89Wifi.kext/Contents/MacOS"
for f in RTW89Wifi RTW89WifiInterface; do
  $CXX $CF -fapple-kext -std=c++17 -c $f.cpp -o "$OUT/obj/$f.o"
done
$CC $CF -c kmod_info.c -o "$OUT/obj/kmod_info.o"
$CXX -arch x86_64 -mmacosx-version-min=27.0 -nostdlib -Xlinker -kext -L"$SDK/usr/lib" \
  -lkmodc++ "$OUT/obj/kmod_info.o" "$OUT/obj/RTW89Wifi.o" "$OUT/obj/RTW89WifiInterface.o" -lkmod -lcc_kext \
  -o "$OUT/RTW89Wifi.kext/Contents/MacOS/RTW89Wifi" 2>&1 | grep -v "^ld: warning: -lcc_kext" || true
plutil -lint Info.plist >/dev/null
cp Info.plist "$OUT/RTW89Wifi.kext/Contents/Info.plist"
echo "built $OUT/RTW89Wifi.kext"
