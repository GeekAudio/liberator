#!/bin/bash
set -euo pipefail

usage() {
    echo "usage: $0 [--iterations N] [--threads N] HOST [HOST ...]" >&2
}

iterations=16
threads=4
hosts=()
while (($#)); do
    case "$1" in
        --iterations)
            (($# >= 2)) || { usage; exit 2; }
            iterations=$2
            shift 2
            ;;
        --threads)
            (($# >= 2)) || { usage; exit 2; }
            threads=$2
            shift 2
            ;;
        --help|-h)
            usage
            exit 0
            ;;
        --*)
            echo "unknown option: $1" >&2
            usage
            exit 2
            ;;
        *)
            hosts+=("$1")
            shift
            ;;
    esac
done
(( ${#hosts[@]} > 0 )) || { usage; exit 2; }

here=$(cd -P "$(dirname "$0")" && pwd)
tmp_parent=${TMPDIR:-/tmp}
tmp=$(mktemp -d "$tmp_parent/region-abi.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

cc=${CC:-clang}
sdk=${SDKROOT:-${HOST_SDK:-}}
if [[ -z "$sdk" ]]; then
    sdk=$(xcrun --sdk macosx --show-sdk-path)
fi

source="$here/region_abi.c"
absolute_hosts=()
for host in "${hosts[@]}"; do
    [[ -x "$host" ]] || { echo "host is not executable: $host" >&2; exit 2; }
    host_dir=$(cd -P "$(dirname "$host")" && pwd)
    absolute_hosts+=("$host_dir/$(basename "$host")")
done

compile_test() {
    local arch=$1 output=$2
    "$cc" -isysroot "$sdk" -arch "$arch" -mmacosx-version-min=26.0 \
        -O2 -pthread -Wl,-undefined,dynamic_lookup \
        -framework CoreGraphics -framework QuartzCore \
        "$source" -o "$output"
}

native="$tmp/region_abi.x86_64"
guest="$tmp/region_abi.arm64e"
compile_test x86_64 "$native"
compile_test arm64e "$guest"

echo "== Native x86_64 reference =="
REGION_ABI_REPORT_NULL=1 "$native" "$iterations" "$threads"

index=0
for host in "${absolute_hosts[@]}"; do
    index=$((index + 1))
    echo "== Host $index: $host =="
    runlog="$tmp/host-$index.log"
    if (cd "$tmp" && HOME="$tmp" TMPDIR="$tmp/" A2X_GUEST="$guest" "$host" "$iterations" "$threads") >"$runlog" 2>&1; then
        cat "$runlog"
    else
        status=$?
        cat "$runlog" >&2
        echo "host test failed with status $status: $host" >&2
        exit "$status"
    fi
done
