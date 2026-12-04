#!/bin/bash
# build.sh <out> - the kit's nmdsc: universal, stripped, ad-hoc signed. Runs on any Intel or Apple silicon Mac from macOS 10.15
# on, with no developer tools on the target.
set -euo pipefail
out=${1:?usage: build.sh <out>}
here=$(cd "$(dirname "$0")" && pwd)
clang -O2 -Wall -Wextra -arch x86_64 -arch arm64 -mmacosx-version-min=10.15 -o "$out" "$here/nmdsc.c"
strip -x "$out"
codesign -f -s - "$out"
lipo -archs "$out"
