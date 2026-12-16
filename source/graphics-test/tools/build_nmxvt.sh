#!/bin/bash
# build_nmxvt.sh <vulkan-include-dir> <out-dir>: libnmxvt.dylib, the AV1, VP9, H.264 and H.265 VideoToolbox decoders on Vulkan video decode
# (x86_64, macOS 15 and later). The Vulkan loader is opened at run time, so nothing links against it.
set -euo pipefail
VK=${1:?directory with vulkan/ and vk_video/}; OUT=${2:?output directory}
HERE=$(cd "$(dirname "$0")/.." && pwd); V=$HERE/video
mkdir -p "$OUT"
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -dynamiclib -O2 -Wall -Wno-unused-function -fvisibility=hidden \
  -I"$V/vendor/webkit-spi" -I"$VK" -install_name @rpath/libnmxvt.dylib \
  "$V/vt/nmx_vtdec.c" "$V/nmx_vkctx.c" "$V/nmx_vkdec.c" "$V/vendor/av1parse.c" \
  -framework CoreFoundation -framework CoreMedia -framework CoreVideo -framework VideoToolbox \
  -o "$OUT/libnmxvt.dylib" 2> "$OUT/build.err" || { cat "$OUT/build.err"; exit 1; }
bash "$HERE/xkpi/warn_ceiling.sh" nmxvt "$(grep -c ': warning:' "$OUT/build.err" || true)" "$OUT/build.err"
codesign --force --sign - "$OUT/libnmxvt.dylib" >/dev/null
# the registration entry is the only export
n=$(nm -gU "$OUT/libnmxvt.dylib" | awk '{print $3}' | grep -c '^_NMXVT_Register$' || true)
[ "$n" = 1 ] || { echo "STOP: NMXVT_Register is not exported" >&2; exit 1; }
echo "libnmxvt.dylib $(shasum -a 256 "$OUT/libnmxvt.dylib" | cut -c1-8) exports: $(nm -gU "$OUT/libnmxvt.dylib" | wc -l | tr -d ' ')"
