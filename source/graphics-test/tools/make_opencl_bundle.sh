#!/bin/bash
# make_opencl_bundle.sh <rusticl-install> <llvm-install> <libdrm-dylib> <out>
# Assembles the OpenCL part of the AMD/Intel userland (rusticl over Zink on RADV/ANV) as a relocatable directory:
#   <out>/lib/{libRusticlOpenCL.1.dylib, libRusticlOpenCL.dylib, libLLVM.dylib, libclang-cpp.dylib, libdrm.2.dylib}
#   <out>/etc/OpenCL/vendors/rusticl.icd     the library's installed path
# Every dependency that was built outside the system is copied in and referenced as @loader_path, so nothing points at a
# build directory. The result is checked (otool) before it is accepted. package/build.sh takes it as <inputs>/opencl.
set -euo pipefail
R=$1; L=$2; D=$3; OUT=$4
INSTALLED=${NMX_OPENCL_PREFIX:-/Library/NullMoth/gpu-userland/opencl}
for f in "$R/lib/libRusticlOpenCL.1.dylib" "$L/lib/libLLVM.dylib" "$L/lib/libclang-cpp.dylib" "$D"; do
  [ -f "$f" ] || { echo "STOP: missing $f" >&2; exit 1; }
done
rm -rf "$OUT"; mkdir -p "$OUT/lib" "$OUT/etc/OpenCL/vendors"
cp "$R/lib/libRusticlOpenCL.1.dylib" "$L/lib/libLLVM.dylib" "$L/lib/libclang-cpp.dylib" "$OUT/lib/"
cp "$D" "$OUT/lib/libdrm.2.dylib"
ln -s libRusticlOpenCL.1.dylib "$OUT/lib/libRusticlOpenCL.dylib"
cd "$OUT/lib"
chmod u+w *.dylib
# install names and the references between the libraries: all next to each other
install_name_tool -id @rpath/libRusticlOpenCL.1.dylib libRusticlOpenCL.1.dylib
install_name_tool -id @rpath/libLLVM.dylib libLLVM.dylib
install_name_tool -id @rpath/libclang-cpp.dylib libclang-cpp.dylib
install_name_tool -id @rpath/libdrm.2.dylib libdrm.2.dylib
for lib in libRusticlOpenCL.1.dylib libclang-cpp.dylib; do
  # libdrm was linked by absolute path; point it at the copy
  for dep in $(otool -L "$lib" | awk 'NR>1 && /libdrm\.2\.dylib/ {print $1}'); do
    install_name_tool -change "$dep" @rpath/libdrm.2.dylib "$lib"
  done
done
# drop build-directory rpaths, add the library's own directory
for lib in *.dylib; do
  [ -L "$lib" ] && continue
  for rp in $(otool -l "$lib" | awk '/cmd LC_RPATH/ {getline; getline; print $2}'); do
    install_name_tool -delete_rpath "$rp" "$lib"
  done
  install_name_tool -add_rpath @loader_path "$lib"
  # Zink opens @rpath/libvulkan.1.dylib: the loader sits at the top of gpu-userland, two levels up from this bundle's lib
  [ "$lib" = libRusticlOpenCL.1.dylib ] && install_name_tool -add_rpath @loader_path/../.. "$lib"
  strip -x "$lib" 2>/dev/null || true
  codesign --force --sign - "$lib" >/dev/null 2>&1 || true
done
printf '%s/lib/libRusticlOpenCL.1.dylib\n' "$INSTALLED" > "$OUT/etc/OpenCL/vendors/rusticl.icd"
# acceptance: nothing may reference a path outside the system and the bundle
bad=0
for lib in *.dylib; do
  [ -L "$lib" ] && continue
  while read -r dep; do
    case "$dep" in
      /usr/lib/*|/System/Library/*|@rpath/*|@loader_path/*) ;;
      *) echo "STOP: $lib references $dep" >&2; bad=1;;
    esac
  done < <(otool -L "$lib" | awk 'NR>1 {print $1}')
  for rp in $(otool -l "$lib" | awk '/cmd LC_RPATH/ {getline; getline; print $2}'); do
    case "$rp" in @loader_path|@loader_path/../..) ;; *) echo "STOP: $lib has rpath $rp" >&2; bad=1;; esac
  done
done
[ $bad = 0 ] || exit 1
echo "opencl bundle ok: $OUT"
