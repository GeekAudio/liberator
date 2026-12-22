#!/bin/bash
# build.sh <out> - the kit's nmwifirename: universal, stripped, ad-hoc signed. Runs on any Intel or Apple silicon Mac
# from macOS 10.15 on, with no developer tools on the target (it needs only /usr/bin/plutil and /bin/rm).
set -euo pipefail
out=${1:?usage: build.sh <out>}
here=$(cd "$(dirname "$0")" && pwd)
clang -O2 -Wall -Wextra -arch x86_64 -arch arm64 -mmacosx-version-min=10.15 -o "$out" "$here/nmwifirename.c"
strip -x "$out"
codesign -f -s - "$out"
lipo -archs "$out"
