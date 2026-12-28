#!/bin/bash
# Use the same export as the macOS host. Only the target, preload dependency
# and signature identifier differ. This creates an isolated test template.
set -euo pipefail
[[ $# == 2 ]] || { echo 'Usage: bash build-catalyst.sh EXPORTED_SOURCE NEW_OUTPUT_DIRECTORY' >&2; exit 2; }
[[ $(sw_vers -buildVersion) == 26B123 && $(sysctl -n hw.cputype) == 7 &&
   $(sysctl -n hw.optional.x86_64) == 1 && $(sysctl -n kern.osrelease) == 27.2.0 ]]
root=$(cd "$1" && pwd -P)
test -f "$root/tests/native/stack_layout_cache.c"
export A2XPRE=/usr/libexec/a2x/a2xpre.dylib
[[ $(shasum -a 256 < "$A2XPRE" | cut -d ' ' -f1) == c5a641e20c6b319ce262f35501e4a33ad371518f3538954234494cdccf245193 ]] ||
    { echo 'Expected the Beta 12 a2xpre.dylib dependency' >&2; exit 2; }
export ARM2X86_SRC="$root/source/translator" A2X_SHIP=1 HOST_MACABI=27.2
export HOST_SDK="${HOST_SDK:-$(xcrun --sdk macosx --show-sdk-path)}"
export HOST_LD_DIR="${HOST_LD_DIR:-$(dirname "$(xcrun --find ld)")}"
export ARM2X86_LLVM="${ARM2X86_LLVM:-$(dirname "$(command -v clang)")}"
export PYTHONDONTWRITEBYTECODE=1
unset A2X_BUILD_ID A2X_APP_PROFILE
if grep -q __arm2x86_abi_spi_CGRegionGetBoundingBox "$root/source/interp/abi_spi.c"; then
    export A2X_BUILD_ID="r27 GeekAudio-R5.1-26B123-cat"
fi
for tool in clang llc; do [[ -x "$ARM2X86_LLVM/$tool" ]]; done
mkdir "$2"
out=$(cd "$2" && pwd -P)
tmp=$(mktemp -d "$out/.build.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
cp -R "$root/source/interp" "$tmp/interp"
cp "$ARM2X86_SRC"/xlat{,2}.py "$tmp/"
bash "$tmp/interp/mkhost.sh" "$tmp/a2xhost-cat"
codesign -fs - --timestamp=none -i .a2xhost-cat "$tmp/a2xhost-cat"
codesign --verify --strict "$tmp/a2xhost-cat"
mv "$tmp/a2xhost-cat" "$out/a2xhost-cat"
shasum -a 256 "$out/a2xhost-cat"
