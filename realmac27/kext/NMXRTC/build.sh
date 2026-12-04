#!/bin/bash
# build.sh <out dir>: NMXRTC.kext from nmx_rtc.cpp (Kernel.framework headers of the installed SDK only). x86_64, the
# kernel-extension way: -mkernel -fapple-kext, linked with -kext. First runs the host test of the date arithmetic.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: build.sh <out dir>}
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cc -Wall -Werror "$HERE/nmx_rtc_test.c" -I"$HERE" -o "$T/test" && "$T/test" | tail -1 | grep -q "all passed" || { echo "STOP: the date arithmetic test failed"; exit 1; }
SDK=$(xcrun --sdk macosx --show-sdk-path); KF=$SDK/System/Library/Frameworks/Kernel.framework/Headers
xcrun clang++ -arch x86_64 -mmacosx-version-min=15.0 -ffile-prefix-map="$HERE"=/src -mkernel -fapple-kext -nostdinc \
  -isysroot "$SDK" -I"$KF" -I"$HERE" -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT -std=c++17 \
  -fno-rtti -fno-exceptions -fno-builtin -fno-common -O2 -g0 -Wall -Werror -Wno-unused-parameter \
  -Wno-deprecated-declarations -Wno-inconsistent-missing-override -c "$HERE/nmx_rtc.cpp" -o "$T/nmx_rtc.o"
# The kmod info record. kmutil refuses a kext without _kmod_info ("kexts must have a _kmod_info symbol") and the boot
# loader cannot inject one either; Xcode writes this file for a kext target, a command-line build has to write it itself.
cat > "$T/info.c" <<'INFO'
#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL(com.nullmoth.NMXRTC, "1.0.0", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
INFO
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -mkernel -fapple-kext -nostdinc -isysroot "$SDK" -I"$KF" -DKERNEL \
  -c "$T/info.c" -o "$T/info.o"
K="$OUT/NMXRTC.kext/Contents"
rm -rf "$OUT/NMXRTC.kext"; mkdir -p "$K/MacOS"
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -fapple-kext -nostdlib -Xlinker -kext "$T/nmx_rtc.o" "$T/info.o" \
  -lkmodc++ -lkmod -lcc_kext -o "$K/MacOS/NMXRTC"
nm "$K/MacOS/NMXRTC" | grep -q " D _kmod_info$" || { echo "STOP: the kext has no _kmod_info; kmutil and the boot loader would refuse it"; exit 1; }
cp "$HERE/Info.plist" "$K/Info.plist"
echo "NMXRTC $(shasum -a 256 "$K/MacOS/NMXRTC" | cut -c1-8) $(stat -f %z "$K/MacOS/NMXRTC") B"
