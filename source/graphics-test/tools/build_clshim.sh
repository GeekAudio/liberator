#!/bin/bash
# build_clshim.sh <ICD-Loader source dir> <OpenCL-Headers dir> <out-dir>: libnmxclshim.dylib (x86_64 unless ARCH is set, macOS 15 and later).
# Insert it into a process with DYLD_INSERT_LIBRARIES (tools/nmx-opencl-run does) and that process's OpenCL calls reach the ICD
# files in /Library/NullMoth/gpu-userland/opencl/etc/OpenCL/vendors, i.e. rusticl on the AMD or Intel GPU.
set -euo pipefail
L=${1:?loader dir}; H=${2:?headers dir}; OUT=${3:?out dir}
HERE=$(cd "$(dirname "$0")/.." && pwd); SDK=$(xcrun --sdk macosx --show-sdk-path)
mkdir -p "$OUT/gen"
printf "/* the loader has no secure_getenv here */\n" > "$OUT/gen/icd_cmake_config.h"
python3 "$HERE/tools/gen_clshim.py" "$L" "$SDK/System/Library/Frameworks/OpenCL.framework/OpenCL.tbd" "$OUT/gen"
VENDORS=${NMX_ICD_VENDORS:-/Library/NullMoth/gpu-userland/opencl/etc/OpenCL/vendors}
ARCH=${ARCH:-x86_64}
# the loader sources are compiled with every cl* function renamed; the interposing file is compiled without, so that the framework's
# names in it stay the framework's
xcrun clang -arch "$ARCH" -mmacosx-version-min=15.0 -c -O2 -w -fvisibility=hidden \
  -include "$OUT/gen/rename.h" -I"$H" -I"$L/loader" -I"$L/include" -I"$OUT/gen" -DCL_TARGET_OPENCL_VERSION=310 -DCL_NO_NON_ICD_DISPATCH_EXTENSION_PROTOTYPES \
  -DOPENCL_ICD_LOADER_VERSION_MAJOR=3 -DOPENCL_ICD_LOADER_VERSION_MINOR=0 -DOPENCL_ICD_LOADER_VERSION_REV=6 \
  "$L/loader/icd.c" "$L/loader/icd_dispatch.c" "$L/loader/icd_dispatch_generated.c" "$L/loader/icd_trace.c" \
  "$L/loader/linux/icd_linux.c" "$L/loader/linux/icd_linux_library.c" "$L/loader/linux/icd_linux_envvars.c" 2>"$OUT/build.err" || { tail -20 "$OUT/build.err"; exit 1; }
mv ./*.o "$OUT/" 2>/dev/null || true
xcrun clang -arch "$ARCH" -mmacosx-version-min=15.0 -c -O2 -w -fvisibility=hidden -DNMX_ICD_VENDORS_DEFAULT="\"$VENDORS\"" "$OUT/gen/shim.c" -o "$OUT/shim.o" 2>>"$OUT/build.err" || { tail -20 "$OUT/build.err"; exit 1; }
xcrun clang -arch "$ARCH" -mmacosx-version-min=15.0 -dynamiclib -install_name @rpath/libnmxclshim.dylib -o "$OUT/libnmxclshim.dylib.tmp" \
  "$OUT"/icd.o "$OUT"/icd_dispatch.o "$OUT"/icd_dispatch_generated.o "$OUT"/icd_trace.o "$OUT"/icd_linux.o "$OUT"/icd_linux_library.o "$OUT"/icd_linux_envvars.o \
  "$OUT/shim.o" -framework OpenCL 2>>"$OUT/build.err" || { tail -20 "$OUT/build.err"; exit 1; }
mv "$OUT/libnmxclshim.dylib.tmp" "$OUT/libnmxclshim.dylib"
codesign --force --sign - "$OUT/libnmxclshim.dylib" >/dev/null
echo "libnmxclshim.dylib $(shasum -a 256 "$OUT/libnmxclshim.dylib" | cut -c1-8), $(wc -l < "$OUT/gen/shim.c") lines of tuples"
