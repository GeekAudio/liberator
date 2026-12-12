#!/bin/bash
# Intel macOS 27.2 (26B123). Run with an absolute path to an A2X host
# built by A2X_APP_PROFILE=MenuBarAgent bash source/interp/mkhost-mac3.sh ...
# The ControlCenter profile uses the same bridges. Only local test guests run.
set -e
host=${1:?path to a menu profile host}
src=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
sdk=${HOST_SDK:-$(xcrun --show-sdk-path)}
clang=${CC:-clang}
swift=${SWIFTC:-swiftc}
ldflags=()
if [[ -n "${HOST_LD_DIR:-}" ]]; then
    ldflags=(-B"$HOST_LD_DIR" -fuse-ld="$HOST_LD_DIR/ld")
fi

"$clang" -O2 -arch x86_64 -isysroot "$sdk" "${ldflags[@]}" \
    "$src/swift_stack_tail.c" "$src/../../source/interp/swift_door.s" -o "$out/tail"
"$out/tail"

export SWIFT_DETERMINISTIC_HASHING=1
for arch in x86_64 arm64 arm64e; do
    target="$arch-apple-macosx27.2"
    flags=()
    if [[ "$arch" == arm64e ]]; then flags=(-D CHECK_BOUND_WITNESSES); fi
    "$clang" -O2 -target "$target" -isysroot "$sdk" "${ldflags[@]}" \
        "$src/swift_cells.c" -L"$sdk/usr/lib/swift" -lswiftCore -o "$out/cells-$arch"
    for test in swift_dictionary swift_witness swift_keypath menu_views; do
        extra=()
        if [[ "$test" == menu_views ]]; then
            extra=("$src/menu_views.m" -framework Foundation)
        fi
        "$swift" -O -target "$target" -sdk "$sdk" -parse-as-library "${flags[@]}" \
            -module-cache-path "$out/modules" -emit-object "$src/$test.swift" -o "$out/$test.o"
        "$clang" -target "$target" -isysroot "$sdk" "${ldflags[@]}" \
            "$out/$test.o" "${extra[@]}" -L"$sdk/usr/lib/swift" -lswiftCore -o "$out/$test-$arch"
    done
    for test in cells swift_dictionary swift_witness swift_keypath menu_views; do
        if [[ "$arch" == x86_64 ]]; then
            "$out/$test-$arch"
        else
            for slots in 0 1; do
                echo "$test $arch slots=$slots"
                ARM2X86_SLOTS=$slots "$host" "$out/$test-$arch"
            done
        fi
    done
done
