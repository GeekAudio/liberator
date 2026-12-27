#!/bin/bash
# Compile only the framebuffer binary. Accept an exported source tree and a new output directory.
set -euo pipefail
[[ $# == 2 && ! -e "$2" && ! -L "$2" ]] || {
    echo 'Usage: OGKM=/path/to/open-gpu-kernel-modules bash build-nvrmfb.sh /path/to/fb-src /path/to/new-output' >&2
    exit 2
}
: "${OGKM:?Set OGKM to the extracted NVIDIA open-gpu-kernel-modules 620.70.06 tree}"
: "${SDKROOT:=$(xcrun --sdk macosx --show-sdk-path)}"
: "${CXX:=$(xcrun --find clang++)}"
: "${LD_X64:=$(xcrun --find ld)}"
: "${KSDK:=$SDKROOT}"
grep -Eq '^NVIDIA_VERSION[[:space:]]*=[[:space:]]*620\.70\.06[[:space:]]*$' "$OGKM/version.mk" ||
    { echo 'Expected NVIDIA headers 620.70.06' >&2; exit 1; }
SRC="$(cd "$1/source/nvidia/kexts" && pwd)"
KMS="$OGKM/src/nvidia-modeset"
KHDR="$KSDK/System/Library/Frameworks/Kernel.framework/Headers"
[[ -f "$SRC/NVRMFB/fb/nvrm-fb.cpp" && -d "$KHDR" && -d "$KMS/kapi" ]]
mkdir -m 755 "$2"
OUT="$(cd "$2" && pwd)"
export TMPDIR="$OUT"
INC=( -I"$KHDR" -I"$SRC/NVRMFB" -I"$SRC/NVRMFB/fb"
    -I"$OGKM/src/nvidia/arch/nvalloc/unix/include" -I"$OGKM/src/common/sdk/nvidia/inc" -I"$OGKM/src/common/inc" -I"$OGKM/src/common/shared/inc"
    -I"$KMS/os-interface/include" -I"$KMS/kapi/interface" -I"$KMS/kapi/include" -I"$KMS/interface" -I"$KMS/include"
    -I"$OGKM/src/common/unix/common/inc" -I"$OGKM/src/common/modeset" -I"$OGKM/src/common/unix/common/utils/interface" )
CFLAGS=( -isysroot "$SDKROOT" -arch x86_64 -mmacosx-version-min=15.0 -fapple-kext -mkernel -nostdinc "${INC[@]}"
    -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT
    -std=c++17 -fno-rtti -fno-exceptions -fno-builtin -fno-common
    -Wall -Wno-unused-parameter -Wno-inconsistent-missing-override -Wno-unused-function -Wframe-larger-than=8192 -O2 )
"$CXX" "${CFLAGS[@]}" -c "$SRC/NVRMFB/fb/nvrm-fb.cpp" -o "$OUT/fb.o"
"$CXX" -isysroot "$SDKROOT" --ld-path="$LD_X64" -arch x86_64 -mmacosx-version-min=15.0 -fapple-kext -nostdlib \
    -Xlinker -kext -lkmodc++ -lkmod -lcc_kext "$OUT/fb.o" -o "$OUT/NVRMFB"
shasum -a 256 "$OUT/NVRMFB"
