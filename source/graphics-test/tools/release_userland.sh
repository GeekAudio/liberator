#!/bin/bash
# release_userland.sh <work-dir> <out-dir>: the AMD/Intel Vulkan userland (RADV, ANV, libdrm for Darwin, the Vulkan loader) built from pinned
# sources on the build Mac (an Apple-silicon Mac: Xcode, Homebrew llvm@22, spirv-tools, cmake, pkg-config, python meson/ninja in
# /opt/nullmoth/build/gpu-src/venv). x86_64 for macOS 15 and later, installed under /Library/NullMoth/gpu-userland.
# Output <out-dir>: lib/ (libvulkan, libvulkan_radeon, libvulkan_intel, libdrm, libdrm_amdgpu), share/vulkan/icd.d, share/libdrm/amdgpu.ids,
# and MANIFEST.json (every pin and the sha-256 of every file). package/build.sh refuses a userland directory without that manifest.
# Stages (each is skipped when its output exists in <work-dir>/done): host tools for Mesa (the host's mesa_clc needs libclc and the SPIR-V
# translator built from pinned sources), libdrm and Mesa cross-built for x86_64, the Vulkan loader.
set -euo pipefail
W=$(mkdir -p "${1:?work dir}" && cd "$1" && pwd); OUT=${2:?out dir}
HERE=$(cd "$(dirname "$0")/.." && pwd)
VENV=${NMX_VENV:-/opt/nullmoth/build/gpu-src/venv}
BREW=${NMX_BREW:-/opt/homebrew}
export PATH="$VENV/bin:$BREW/bin:$PATH"
LLVM=$BREW/opt/llvm@22
JOBS=${JOBS:-8}
# ---- pins ----
MESA_URL=https://gitlab.freedesktop.org/mesa/mesa.git;           MESA_REV=90a959ebba9dbb36f2ea5176091c15d6ebdd0af0   # mesa-26.3.0-rc3 (was bffd9194, main)
LIBDRM_URL=https://gitlab.freedesktop.org/mesa/drm.git;          LIBDRM_REV=b97cbde15c5c3abfe44d78e8f57139e50f612fec
LLVM_URL=https://github.com/llvm/llvm-project.git;               LLVM_TAG=llvmorg-22.1.8      # libclc only; the compiler is Homebrew's llvm@22 (22.1.8)
SPVLLVM_URL=https://github.com/KhronosGroup/SPIRV-LLVM-Translator.git; SPVLLVM_REV=b4c9189bcba7ed9a1189d6a2c27edc3d9a3d5277
SPVHDR_URL=https://github.com/KhronosGroup/SPIRV-Headers.git;    SPVHDR_REV=575b6512579ebde466ed3dfc04e413439d14d95d   # spirv-headers-tag.conf of the translator
GLSLANG_URL=https://github.com/KhronosGroup/glslang.git;         GLSLANG_REV=79c91f375f7e278cf99d6925c2b8d3de83ef0f53
VKLOADER_URL=https://github.com/KhronosGroup/Vulkan-Loader.git;  VKLOADER_TAG=v1.4.362; VKLOADER_REV=b8b96a2862bff1eed468e602d43f706beae89cf1
VKHDR_URL=https://github.com/KhronosGroup/Vulkan-Headers.git;    VKHDR_TAG=v1.4.362;    VKHDR_REV=ee2ec5fd83dafce291024683b50dc89219333076
# setup copies the package's gpu-userland to /Library/NullMoth/gpu-userland and then, flat, into /Library/GPUBundles/nvmtl, where the Metal plugin opens
# radeon_icd.json, intel_icd.json, libvulkan_radeon.dylib, libvulkan_intel.dylib and libvulkan.dylib at the top level. So the output is laid out as that
# directory, and the libraries are built for that prefix (libdrm_amdgpu reads share/libdrm/amdgpu.ids from it).
PREFIX=/Library/GPUBundles/nvmtl
# Mesa leaves H.264 and HEVC decode out of its default build and tells distributors to consult legal counsel before enabling them (patents).
# They are enabled only when the release owner sets NMX_VIDEO_CODECS, e.g. NMX_VIDEO_CODECS=all_free,h264dec,h265dec. libnmxvt claims H.264 and H.265 only
# when the driver exposes it and the switch NMXVT is on, and never where Apple has its own hardware decoder.
VIDEO_CODECS=${NMX_VIDEO_CODECS:-all_free}
export NMXPIN_MESA=$MESA_REV NMXPIN_LIBDRM=$LIBDRM_REV NMXPIN_LLVM_LIBCLC=$LLVM_TAG NMXPIN_SPIRV_LLVM_TRANSLATOR=$SPVLLVM_REV NMXPIN_SPIRV_HEADERS=$SPVHDR_REV \
  NMXPIN_GLSLANG=$GLSLANG_REV NMXPIN_VULKAN_LOADER=$VKLOADER_TAG@$VKLOADER_REV NMXPIN_VULKAN_HEADERS=$VKHDR_TAG@$VKHDR_REV
mkdir -p "$W/src" "$W/done" "$W/native" "$W/sysroot-x86" "$W/stage"
fetch() { # name url rev [sparse paths...]
  local n=$1 u=$2 r=$3; shift 3
  [ -d "$W/src/$n/.git" ] && [ "$(git -C "$W/src/$n" rev-parse HEAD 2>/dev/null)" = "$r" ] && return 0
  rm -rf "$W/src/$n"; git init -q "$W/src/$n"; git -C "$W/src/$n" remote add origin "$u"
  git -C "$W/src/$n" fetch -q --depth 1 origin "$r"; git -C "$W/src/$n" checkout -q FETCH_HEAD
  [ "$(git -C "$W/src/$n" rev-parse HEAD)" = "$r" ] || { echo "STOP: $n is not at $r" >&2; exit 1; }
}
stage() { [ -e "$W/done/$1" ] && { echo "== $1 (done)"; return 1; }; echo "== $1 $(date)"; return 0; }
NATIVE_PC="$W/native/lib/pkgconfig:$W/native/share/pkgconfig:$BREW/opt/spirv-tools/lib/pkgconfig"

# ---- host tools ----
if stage native-spirv-translator; then
  fetch spvhdr "$SPVHDR_URL" "$SPVHDR_REV"; fetch spvllvm "$SPVLLVM_URL" "$SPVLLVM_REV"
  cmake -S "$W/src/spvllvm" -B "$W/build/spvllvm" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$W/native" -DLLVM_DIR="$LLVM/lib/cmake/llvm" \
    -DLLVM_EXTERNAL_SPIRV_HEADERS_SOURCE_DIR="$W/src/spvhdr" -DLLVM_SPIRV_BUILD_EXTERNAL=YES -DBUILD_SHARED_LIBS=OFF -DLLVM_SPIRV_INCLUDE_TESTS=OFF >/dev/null
  ninja -C "$W/build/spvllvm" -j"$JOBS" install >/dev/null; touch "$W/done/native-spirv-translator"
fi
if stage native-libclc; then
  rm -rf "$W/src/llvm-project"; git clone -q --depth 1 --branch "$LLVM_TAG" --filter=blob:none --sparse "$LLVM_URL" "$W/src/llvm-project"
  git -C "$W/src/llvm-project" sparse-checkout set libclc cmake llvm/cmake third-party runtimes >/dev/null
  cmake -S "$W/src/llvm-project/libclc" -B "$W/build/libclc" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$W/native" -DLLVM_DIR="$LLVM/lib/cmake/llvm" \
    -DLLVM_SPIRV="$W/native/bin/llvm-spirv" -DLIBCLC_TARGETS_TO_BUILD="spirv-mesa3d-;spirv64-mesa3d-" -DLIBCLC_USE_SPIRV_BACKEND=OFF >/dev/null
  ninja -C "$W/build/libclc" -j"$JOBS" install >/dev/null; touch "$W/done/native-libclc"
fi
if stage native-glslang; then
  fetch glslang "$GLSLANG_URL" "$GLSLANG_REV"
  cmake -S "$W/src/glslang" -B "$W/build/glslang" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$W/native" -DALLOW_EXTERNAL_SPIRV_TOOLS=ON \
    -DENABLE_OPT=ON -DBUILD_EXTERNAL=OFF >/dev/null
  ninja -C "$W/build/glslang" -j"$JOBS" install >/dev/null; touch "$W/done/native-glslang"
fi

# ---- sources with our patches ----
fetch mesa "$MESA_URL" "$MESA_REV"; fetch libdrm "$LIBDRM_URL" "$LIBDRM_REV"
for p in mesa libdrm; do
  if git -C "$W/src/$p" diff --quiet && git -C "$W/src/$p" diff --cached --quiet; then git -C "$W/src/$p" apply --index "$HERE/patches/$p-macos.patch"; fi
  git -C "$W/src/$p" diff --cached --quiet && { echo "STOP: the $p patch changed nothing" >&2; exit 1; }
done
find "$W/src/mesa" "$W/src/libdrm" \( -name '*.orig' -o -name '*.rej' \) | grep . && { echo "STOP: stray .orig/.rej files" >&2; exit 1; } || true
# the compiler is Homebrew's clang 22.1.8, the one the tested builds used (Apple clang 21 gives code about 10% larger, never run on a GPU here)
CC=$LLVM/bin/clang; CXX=$LLVM/bin/clang++
[ -x "$CC" ] || { echo "STOP: $CC is missing (brew install llvm@22)" >&2; exit 1; }
SDK=$(xcrun --sdk macosx --show-sdk-path)
sed "s#@SYSROOT@#$W/libdrm-root#;s#@PKGDIR@#$W/libdrm-root$PREFIX/lib/pkgconfig#;s#@PKGCONFIG@#$BREW/bin/pkg-config#;s#@CC@#$CC#g;s#@CXX@#$CXX#g" "$HERE/userland/x86_64-macos.ini.in" > "$W/x86_64-macos.ini"
printf "\n[built-in options]\nc_args = ['-isysroot', '%s']\ncpp_args = ['-isysroot', '%s']\nc_link_args = ['-isysroot', '%s']\ncpp_link_args = ['-isysroot', '%s']\n" "$SDK" "$SDK" "$SDK" "$SDK" >> "$W/x86_64-macos.ini"

if stage native-mesa-clc; then
  PKG_CONFIG_PATH="$NATIVE_PC" PATH="$LLVM/bin:$W/native/bin:$PATH" meson setup "$W/build/mesa-native" "$W/src/mesa" -Dbuildtype=release -Dprefix="$W/native" \
    -Dmesa-clc=enabled -Dinstall-mesa-clc=true -Dvulkan-drivers= -Dgallium-drivers= -Dplatforms= -Dglx=disabled -Degl=disabled -Dgbm=disabled \
    -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Dllvm=enabled >"$W/build/mesa-native.log" 2>&1 || { tail -20 "$W/build/mesa-native.log"; exit 1; }
  PATH="$LLVM/bin:$W/native/bin:$PATH" ninja -C "$W/build/mesa-native" -j"$JOBS" install >/dev/null; touch "$W/done/native-mesa-clc"
fi

# ---- x86_64 ----
if stage libdrm; then
  meson setup "$W/build/libdrm" "$W/src/libdrm" -Dprefix="$PREFIX" -Damdgpu=enabled -Dintel=disabled -Dradeon=disabled -Dnouveau=disabled -Dvmwgfx=disabled \
    -Detnaviv=disabled -Dexynos=disabled -Domap=disabled -Dtegra=disabled -Dcairo-tests=disabled -Dvalgrind=disabled -Dman-pages=disabled -Dtests=false \
    "-Dc_args=-ffile-prefix-map=$W=/src" --cross-file="$W/x86_64-macos.ini" >"$W/build/libdrm.log" 2>&1 || { tail -20 "$W/build/libdrm.log"; exit 1; }
  DESTDIR="$W/libdrm-root" ninja -C "$W/build/libdrm" install >/dev/null; touch "$W/done/libdrm"
fi
if stage mesa; then
  PATH="$W/native/bin:$PATH" meson setup "$W/build/mesa" "$W/src/mesa" -Dbuildtype=release -Dprefix="$PREFIX" -Dmesa-clc=system -Dvulkan-drivers=amd,intel \
    -Dgallium-drivers= -Dplatforms= -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Dllvm=disabled -Dtools=drm-shim -Dvideo-codecs="$VIDEO_CODECS" \
    -Dvulkan-loader-rpath="$PREFIX" "-Dc_args=-ffile-prefix-map=$W=/src" --cross-file="$W/x86_64-macos.ini" >"$W/build/mesa.log" 2>&1 || { tail -30 "$W/build/mesa.log"; exit 1; }
  PATH="$W/native/bin:$PATH" DESTDIR="$W/stage" ninja -C "$W/build/mesa" -j"$JOBS" install >/dev/null; touch "$W/done/mesa"
fi
if stage vulkan-loader; then
  fetch vkhdr "$VKHDR_URL" "$VKHDR_REV"; fetch vkloader "$VKLOADER_URL" "$VKLOADER_REV"
  cmake -S "$W/src/vkhdr" -B "$W/build/vkhdr" -G Ninja -DCMAKE_INSTALL_PREFIX="$W/hdr-root" >/dev/null && ninja -C "$W/build/vkhdr" install >/dev/null
  cmake -S "$W/src/vkloader" -B "$W/build/vkloader" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=x86_64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
    -DCMAKE_INSTALL_PREFIX="$W/stage$PREFIX" -DCMAKE_PREFIX_PATH="$W/hdr-root" -DVULKAN_HEADERS_INSTALL_DIR="$W/hdr-root" -DBUILD_TESTS=OFF \
    -DCMAKE_INSTALL_NAME_DIR="@rpath" >"$W/build/vkloader.log" 2>&1 || { tail -20 "$W/build/vkloader.log"; exit 1; }
  ninja -C "$W/build/vkloader" -j"$JOBS" install >/dev/null; touch "$W/done/vulkan-loader"
fi

# ---- assemble: the flat directory setup copies into /Library/GPUBundles/nvmtl ----
rm -rf "$OUT"; mkdir -p "$OUT/share/libdrm" "$OUT/share/drirc.d"
S="$W/stage$PREFIX"; D="$W/libdrm-root$PREFIX"
cp -a "$S"/lib/libvulkan.1.4.362.dylib "$S"/lib/libvulkan.1.dylib "$S"/lib/libvulkan.dylib "$S"/lib/libvulkan_radeon.dylib "$S"/lib/libvulkan_intel.dylib "$OUT/"
cp -a "$D"/lib/libdrm.2.dylib "$D"/lib/libdrm_amdgpu.1.dylib "$OUT/"
cp "$D/share/libdrm/amdgpu.ids" "$OUT/share/libdrm/"
cp "$S"/share/drirc.d/*.conf "$OUT/share/drirc.d/"
# the ICD manifests the plugin opens by these names; the library path is relative, which the loader resolves against the manifest's own directory
for v in radeon intel; do
  api=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["ICD"]["api_version"])' "$S/share/vulkan/icd.d/${v}_icd.x86_64.json")
  sed "s#@LIB@#libvulkan_$v.dylib#;s#@API@#$api#" "$HERE/userland/icd.json.in" > "$OUT/${v}_icd.json"
done
# install names: every library is @rpath/<name>, and the ones that depend on a sibling look in their own directory
cd "$OUT"
for l in libdrm.2 libdrm_amdgpu.1 libvulkan_radeon libvulkan_intel; do
  install_name_tool -id @rpath/$l.dylib $l.dylib
  for dep in $(otool -L $l.dylib | awk 'NR>1 {print $1}' | grep -E "/(libdrm\.2|libdrm_amdgpu\.1)\.dylib$" | grep -v "^@rpath/" || true); do
    install_name_tool -change "$dep" "@rpath/$(basename "$dep")" $l.dylib
  done
  install_name_tool -add_rpath @loader_path $l.dylib
done
for l in "$OUT"/*.dylib; do [ -L "$l" ] || codesign --force --sign - "$l" >/dev/null 2>&1 || true; done
# the layout the plugin and setup rely on (userland/LAYOUT.txt)
while read -r f; do
  case "$f" in ''|\#*) continue;; esac
  [ -e "$OUT/$f" ] || { echo "STOP: $f is missing from the userland output" >&2; exit 1; }
done < "$HERE/userland/LAYOUT.txt"
python3 - "$OUT" <<'PYEOF'
import hashlib, json, os, sys
out = sys.argv[1]
pins = {k: v for k, v in os.environ.items() if k.startswith("NMXPIN_")}
files = {}
for d, _, fs in os.walk(out):
    for f in fs:
        p = os.path.join(d, f)
        if os.path.islink(p):
            files[os.path.relpath(p, out)] = "-> " + os.readlink(p)
        else:
            files[os.path.relpath(p, out)] = hashlib.sha256(open(p, "rb").read()).hexdigest()
files.pop("MANIFEST.json", None)
json.dump({"pins": pins, "files": files}, open(os.path.join(out, "MANIFEST.json"), "w"), indent=1, sort_keys=True)
print(len(files), "files")
PYEOF
python3 "$HERE/tools/verify_userland_manifest.py" "$OUT"
echo "userland built into $OUT"
