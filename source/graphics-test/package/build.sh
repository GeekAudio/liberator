#!/bin/bash
# package/build.sh <product> <version> <inputs> <out>: one product's package, nullmoth-<product>-<version>.tar.gz.
#   audio      <inputs>/NMXAudio.kext                    -> pkgroot/NMXAudio.kext + audio/package/{install,uninstall}.sh
#   amd-intel  <inputs>/{NMXGPU.kext, accel/15/NMXAccel.kext, accel/26/NMXAccel.kext, NMXNPU.kext, userland, npu-user,
#              nmxnpu-source.tar.gz, opencl (optional)}  -> pkgroot/Library/NullMoth/{kexts/<major>, gpu-userland[/opencl], npu, bin}
#              (1401's setup installs it: it also sets the OpenCore boot arguments and fetches the GPU firmware)
# Every file is listed in pkgroot/SHA256SUMS (checked with shasum --strict); the tarball's own SHA-256 is printed for
# the pin in 1401. NMXNPU is GPL-2.0: its complete corresponding source is written beside the package.
set -euo pipefail
PRODUCT=$1; V=$2; IN=$(cd "$3" && pwd); OUT=$4
HERE=$(cd "$(dirname "$0")/.." && pwd)
need() { [ -e "$1" ] || { echo "STOP: missing $1" >&2; exit 1; }; }
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
T=$(mktemp -d /private/var/tmp/nmx-pkg.XXXXXX); trap 'rm -rf "$T"' EXIT
P=$T/pkgroot; mkdir -p "$P"
case "$PRODUCT" in
  audio)
    need "$IN/NMXAudio.kext/Contents/MacOS/NMXAudio"
    ditto "$IN/NMXAudio.kext" "$P/NMXAudio.kext"
    install -m 755 "$HERE/audio/package/install.sh" "$HERE/audio/package/uninstall.sh" "$P/"
    ;;
  amd-intel)
    for f in NMXGPU.kext/Contents/MacOS/NMXGPU accel/15/NMXAccel.kext/Contents/MacOS/NMXAccel \
             accel/26/NMXAccel.kext/Contents/MacOS/NMXAccel NMXNPU.kext/Contents/MacOS/NMXNPU userland npu-user \
             nmxnpu-source.tar.gz; do need "$IN/$f"; done
    for m in 15 26; do
      K=$P/Library/NullMoth/kexts/$m; mkdir -p "$K"
      # NMXGPU and NMXNPU are the same binaries on 15 and 26; NMXAccel is built per macOS (Tahoe privatised
      # IOAcceleratorFamily2, see accel/nmxaccel_build_all.sh)
      ditto "$IN/NMXGPU.kext" "$K/NMXGPU.kext"; ditto "$IN/NMXNPU.kext" "$K/NMXNPU.kext"
      ditto "$IN/accel/$m/NMXAccel.kext" "$K/NMXAccel.kext"
    done
    # the userland comes only from tools/release_userland.sh: its manifest pins the sources and hashes every file
    python3 "$HERE/tools/verify_userland_manifest.py" "$IN/userland" || { echo "STOP: $IN/userland is not an unchanged output of tools/release_userland.sh" >&2; exit 1; }
    ditto "$IN/userland" "$P/Library/NullMoth/gpu-userland"
    # install-time proof that the Vulkan loader there finds RADV or ANV (run by the setup after it installs the package)
    mkdir -p "$P/Library/NullMoth/bin"; install -m 755 "$HERE/package/check-vulkan.sh" "$P/Library/NullMoth/bin/"
    # OpenCL (rusticl over Zink), optional: <inputs>/opencl made by tools/make_opencl_bundle.sh. It is installed beside
    # the Vulkan userland and only used by the AMD/Intel opt-in; its licences (LLVM, libclc, SPIRV-Tools, the
    # SPIR-V translator, Mesa) travel with it.
    # Hardware AV1 and VP9 decoding (VideoToolbox decoders on Vulkan video decode), optional: <inputs>/video/libnmxvt.dylib made
    # by tools/build_nmxvt.sh. The plugin loads it (only with NMXVT=1) from this directory.
    if [ -f "$IN/video/libnmxvt.dylib" ]; then
      mkdir -p "$P/Library/NullMoth/gpu-userland/video"
      install -m 755 "$IN/video/libnmxvt.dylib" "$P/Library/NullMoth/gpu-userland/video/libnmxvt.dylib"
      mkdir -p "$P/Library/NullMoth/licenses/video"
      cp "$HERE/video/vendor/LICENSE-mickys-nvenc" "$HERE/video/vendor/LICENSE-dav1d" "$HERE/video/vendor/gaussian_sequence.h" "$HERE/video/vendor/webkit-spi/SOURCE" "$P/Library/NullMoth/licenses/video/"
    fi
    if [ -d "$IN/opencl" ]; then
      for f in lib/libRusticlOpenCL.1.dylib lib/libLLVM.dylib lib/libclang-cpp.dylib lib/libdrm.2.dylib \
               etc/OpenCL/vendors/rusticl.icd; do need "$IN/opencl/$f"; done
      ditto "$IN/opencl" "$P/Library/NullMoth/gpu-userland/opencl"
      mkdir -p "$P/Library/NullMoth/licenses/opencl"
      cp "$HERE"/licenses/opencl/* "$P/Library/NullMoth/licenses/opencl/"
    fi
    # licence notices travel with the binaries: the kext carries ported MIT code (THIRD_PARTY.md)
    mkdir -p "$P/Library/NullMoth/licenses"
    cp "$HERE/LICENSE" "$P/Library/NullMoth/licenses/LICENSE"
    cp "$HERE/THIRD_PARTY.md" "$P/Library/NullMoth/licenses/THIRD_PARTY.md"
    ditto "$IN/npu-user" "$P/Library/NullMoth/npu"
    cp "$IN/nmxnpu-source.tar.gz" "$OUT/nmxnpu-source-$V.tar.gz"
    ;;
  amd-intel-extras)
    # The optional userland that is built apart from the kexts: OpenCL (<inputs>/opencl), the AV1/VP9 video decoders
    # (<inputs>/video/libnmxvt.dylib) and the install-time Vulkan check. 1401's setup installs it with amd-intel.
    need "$IN/opencl/lib/libRusticlOpenCL.1.dylib"; need "$IN/video/libnmxvt.dylib"
    mkdir -p "$P/Library/NullMoth/bin" "$P/Library/NullMoth/gpu-userland/video" "$P/Library/NullMoth/licenses/video" "$P/Library/NullMoth/licenses/opencl"
    install -m 755 "$HERE/package/check-vulkan.sh" "$HERE/package/nmx-opencl-run" "$P/Library/NullMoth/bin/"
    ditto "$IN/opencl" "$P/Library/NullMoth/gpu-userland/opencl"
    # the shim that lets programs using Apple's OpenCL framework reach rusticl (tools/build_clshim.sh), optional
    [ -f "$IN/opencl-shim/libnmxclshim.dylib" ] && install -m 755 "$IN/opencl-shim/libnmxclshim.dylib" "$P/Library/NullMoth/gpu-userland/opencl/lib/libnmxclshim.dylib"
    install -m 755 "$IN/video/libnmxvt.dylib" "$P/Library/NullMoth/gpu-userland/video/libnmxvt.dylib"
    cp "$HERE"/licenses/opencl/* "$P/Library/NullMoth/licenses/opencl/"
    cp "$HERE/video/vendor/LICENSE-mickys-nvenc" "$HERE/video/vendor/LICENSE-dav1d" "$HERE/video/vendor/gaussian_sequence.h" "$HERE/video/vendor/webkit-spi/SOURCE" "$P/Library/NullMoth/licenses/video/"
    cp "$HERE/LICENSE" "$HERE/THIRD_PARTY.md" "$P/Library/NullMoth/licenses/"
    ;;
  *) echo "STOP: product is audio, amd-intel or amd-intel-extras" >&2; exit 2;;
esac
echo "$V" > "$P/VERSION"
(cd "$P" && find . -type f ! -name SHA256SUMS | sed 's#^\./##' | LC_ALL=C sort | while read -r f; do shasum -a 256 "$f"; done > SHA256SUMS)
TGZ=$OUT/nullmoth-$PRODUCT-$V.tar.gz
# files owned by root in the archive, whoever built it
COPYFILE_DISABLE=1 tar --uid 0 --gid 0 --uname root --gname root -czf "$TGZ" -C "$T" pkgroot
echo "$(basename "$TGZ") $(shasum -a 256 "$TGZ" | cut -d' ' -f1) $(stat -f %z "$TGZ") B"
