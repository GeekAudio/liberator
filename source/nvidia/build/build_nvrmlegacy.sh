#!/bin/bash
# build_nvrmlegacy.sh SRC OUT - builds NVRMLegacy.kext (x86_64) from kexts/NVRMLegacy.
# Needs the open RM SDK headers (OGKM, default ~/ogkm610) for the escape and parameter-block definitions.
set -uo pipefail
SRC=$1; OUT=$2
[ -f "$SRC/NVRMLegacy/NVRMLegacy.cpp" ] || { echo "STOP: $SRC/NVRMLegacy is not the NVRMLegacy source folder"; exit 2; }
rm -rf "$OUT/NVRMLegacy.kext"; mkdir -p "$OUT/NVRMLegacy.kext/Contents/MacOS"   # never a stale binary beside a new plist
OGKM=${OGKM:-$HOME/ogkm610}
[ -d "$OGKM/src/common/sdk/nvidia/inc" ] || { echo "STOP: $OGKM is not an open-gpu-kernel-modules tree (set OGKM)"; exit 2; }
SDK=$(xcrun --show-sdk-path); KHDR="$SDK/System/Library/Frameworks/Kernel.framework/Headers"
INC=( -I"$OGKM/src/common/sdk/nvidia/inc" -I"$OGKM/src/common/sdk/nvidia/inc/hw" -I"$OGKM/src/nvidia/arch/nvalloc/unix/include"
      -I"$OGKM/src/common/inc" -I"$OGKM/src/nvidia/inc" -I"$OGKM/src/nvidia/interface" )
CFLAGS=( -arch x86_64 -fapple-kext -mkernel -nostdinc -I"$KHDR" "${INC[@]}" -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE
         -std=c++17 -fno-rtti -fno-exceptions -fno-builtin -fno-common -Wall -Wno-unused-parameter
         -Wno-inconsistent-missing-override -O2 -mmacosx-version-min=10.15 )
xcrun clang++ "${CFLAGS[@]}" -c "$SRC/NVRMLegacy/NVRMLegacy.cpp" -o "$OUT/NVRMLegacy.o" 2>"$OUT/nvrmlegacy.err" \
  || { grep -E "error" "$OUT/nvrmlegacy.err" | head -20; exit 1; }
xcrun clang -arch x86_64 -mkernel -nostdinc -I"$KHDR" -DKERNEL -DKERNEL_PRIVATE -mmacosx-version-min=10.15 \
  -c "$SRC/NVRMLegacy/kmod_info.c" -o "$OUT/kmod_info.o" || exit 1   # the kmod_info record a kext must carry
xcrun clang++ -arch x86_64 -fapple-kext -nostdlib -Xlinker -kext -lkmodc++ -lkmod -lcc_kext -mmacosx-version-min=10.15 \
  "$OUT/NVRMLegacy.o" "$OUT/kmod_info.o" -o "$OUT/NVRMLegacy.kext/Contents/MacOS/NVRMLegacy" 2>"$OUT/nvrmlegacy-ld.err" \
  || { head -20 "$OUT/nvrmlegacy-ld.err"; exit 1; }
cp "$SRC/NVRMLegacy/Info.plist" "$OUT/NVRMLegacy.kext/Contents/Info.plist"
echo "NVRMLegacy $(shasum -a 256 "$OUT/NVRMLegacy.kext/Contents/MacOS/NVRMLegacy" | cut -c1-16) $(stat -f %z "$OUT/NVRMLegacy.kext/Contents/MacOS/NVRMLegacy") B"
