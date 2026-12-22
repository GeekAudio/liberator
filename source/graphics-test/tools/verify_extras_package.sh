#!/bin/bash
# verify_extras_package.sh <nullmoth-amd-intel-extras-VERSION.tar.gz> [max-MB]: checks a built extras package: file layout, checksums,
# every dylib x86_64 for macOS 15, ad-hoc or better signature valid, no reference to a build directory, size under the limit.
set -euo pipefail
TGZ=$1; MAX=${2:-400}
T=$(mktemp -d /private/var/tmp/nmx-verify.XXXXXX); trap 'rm -rf "$T"' EXIT
tar -xzf "$TGZ" -C "$T"; P=$T/pkgroot; N=$P/Library/NullMoth; bad=0
fail() { echo "FAIL: $*"; bad=1; }
for f in bin/check-vulkan.sh gpu-userland/video/libnmxvt.dylib gpu-userland/opencl/lib/libRusticlOpenCL.1.dylib gpu-userland/opencl/lib/libLLVM.dylib \
         gpu-userland/opencl/lib/libclang-cpp.dylib gpu-userland/opencl/lib/libnmxclshim.dylib bin/nmx-opencl-run gpu-userland/opencl/lib/libdrm.2.dylib gpu-userland/opencl/etc/OpenCL/vendors/rusticl.icd \
         licenses/opencl/LLVM-LICENSE.TXT licenses/opencl/SPIRV-LLVM-Translator-LICENSE.TXT licenses/THIRD_PARTY.md licenses/video/SOURCE; do
  [ -e "$N/$f" ] || fail "missing $f"
done
(cd "$P" && shasum -a 256 --check --strict SHA256SUMS >/dev/null) || fail "SHA256SUMS does not verify"
for l in $(find "$N/gpu-userland" -name '*.dylib' ! -type l); do
  r=${l#$N/}
  [ "$(lipo -archs "$l")" = x86_64 ] || fail "$r is not x86_64"
  m=$(vtool -show-build "$l" | awk '/minos/{print $2; exit}'); [ "${m%%.*}" -le 15 ] || fail "$r needs macOS $m"
  codesign --verify "$l" 2>/dev/null || fail "$r: signature does not verify"
  otool -L "$l" | tail -n +2 | awk '{print $1}' | grep -Ev '^(/usr/lib/|/System/Library/|@rpath/|@loader_path/)' && fail "$r references a path outside the system and the bundle" || true
done
sz=$(( $(stat -f %z "$TGZ") / 1048576 )); [ "$sz" -le "$MAX" ] || fail "package is $sz MB, limit $MAX"
[ $bad = 0 ] && echo "extras package ok: $(stat -f %z "$TGZ") bytes, $(find "$N" -type f | wc -l | tr -d ' ') files"
exit $bad
