#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")"
CC=${CC:-${ARM2X86_LLVM:+$ARM2X86_LLVM/}clang}
HOST_SDK=${HOST_SDK:-$(xcrun --show-sdk-path)}
HOST_LD_DIR=${HOST_LD_DIR:-$(dirname "$(xcrun --find ld)")}
[[ $# -gt 0 ]] || { echo "Pass one or more paths to isolated test hosts"; exit 2; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/stack-probe.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc=("$CC" -isysroot "$HOST_SDK" -fuse-ld="$HOST_LD_DIR/ld")
"${cc[@]}" -arch x86_64 -O2 -dynamiclib sample.c -o "$tmp/sample.dylib"
"${cc[@]}" -arch arm64 -Wl,-undefined,dynamic_lookup traffic.s -o "$tmp/traffic"
for host in "$@"; do
  echo "== $host =="
  DYLD_INSERT_LIBRARIES="$tmp/sample.dylib" A2X_GUEST="$tmp/traffic" "$host"
done
