#!/bin/bash
# Build an isolated test host. Never install a host or launch a system service.
set -eo pipefail
if [[ $# != 3 ]]; then
    echo "Usage: bash build-host.sh PROFILE EXPORTED_SOURCE NEW_OUTPUT_DIRECTORY" >&2
    exit 2
fi
if [[ $(/usr/sbin/sysctl -n hw.cputype) != 7 || $(/usr/sbin/sysctl -n hw.optional.x86_64) != 1 || $(sw_vers -buildVersion) != 26B123 ]]; then
    echo "Tested target is Intel macOS 27.2 (26B123)." >&2
    exit 2
fi
root=$(cd "$2" && pwd -P)
out=$3
export A2X_APP_PROFILE=
case "$1" in
    a2x-r51)
        probe=source/interp/abi_spi.c
        grep -q __arm2x86_abi_spi_CGRegionGetBoundingBox "$root/$probe"
        grep -q __arm2x86_abi_spi_CA_CGRectApplyTransform "$root/$probe"
        export A2X_BUILD_ID="r27 GeekAudio-R5.1-26B123-mac" ;;
    a2x-r4|a2x-stack-cache) probe=tests/native/stack_layout_cache.c ;;
    finder-spotlight) probe=tests/native/run_spotlight.py ;;
    dock) probe=source/interp/dock_route.h ;;
    MenuBarAgent|ControlCenter) probe=tests/native/menu_class_name.c; export A2X_APP_PROFILE=$1 ;;
    WindowManager) probe=tests/native/window_drag_table.c; export A2X_APP_PROFILE=$1 ;;
    *) echo "Unknown profile $1" >&2; exit 2 ;;
esac
test -f "$root/$probe" || { echo "Export the corresponding patch first." >&2; exit 2; }
export ARM2X86_SRC="$root/source/translator" A2X_SHIP=1 HOST_MINOS=27.2
export HOST_SDK="${HOST_SDK:-$(xcrun --sdk macosx --show-sdk-path)}"
export HOST_LD_DIR="${HOST_LD_DIR:-$(dirname "$(xcrun --find ld)")}"
export ARM2X86_LLVM="${ARM2X86_LLVM:-$(dirname "$(command -v clang)")}"
export PYTHONDONTWRITEBYTECODE=1
for tool in clang llc; do
    [[ -x "$ARM2X86_LLVM/$tool" ]] || { echo "Set ARM2X86_LLVM to the directory with clang and llc." >&2; exit 2; }
done
mkdir "$out"
out=$(cd "$out" && pwd -P)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/liberator-host.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
cp -R "$root/source/interp" "$tmp/interp"
cp "$ARM2X86_SRC"/xlat{,2}.py "$tmp/"
bash "$tmp/interp/mkhost-mac3.sh" "$tmp/a2xhost-mac"
codesign -f -s - --timestamp=none -i .a2xhost-mac "$tmp/a2xhost-mac"
codesign --verify --strict "$tmp/a2xhost-mac"
mv "$tmp/a2xhost-mac" "$out/a2xhost-mac"
echo "Test host only: $out/a2xhost-mac"
