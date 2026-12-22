#!/bin/bash
# Prints the build tool versions next to the ones in tools/build/versions.env and warns on a mismatch. Never fails the build.
# NM_VERSIONS_ENV overrides the file (the test uses it).
set -u -o pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ENVFILE=${NM_VERSIONS_ENV:-$HERE/versions.env}
[ -f "$ENVFILE" ] || { echo "versions: $ENVFILE is missing"; exit 0; }
# shellcheck disable=SC1090
. "$ENVFILE"
check() {  # name wanted have
  local n=$1 want=$2 have=$3
  if [ -z "$have" ]; then echo "versions: $n not installed (pinned ${want:-none})"
  elif [ -n "$want" ] && [ "${have#"$want"}" = "$have" ]; then echo "versions: WARNING $n is $have, pinned $want"
  else echo "versions: $n $have"; fi
}
ver() { "$@" 2>/dev/null | head -1 | grep -oE '[0-9]+\.[0-9]+(\.[0-9]+)?' | head -1; }
check python "${PYTHON:-}" "$(ver python3 --version)"
check swift "${SWIFT:-}" "$(xcrun swiftc --version 2>/dev/null | sed -n 's/.*Swift version \([0-9][0-9.]*\).*/\1/p' | head -1)"
check rust "${RUST:-}" "$(ver rustc --version)"
check cargo "${CARGO:-}" "$(ver cargo --version)"
check dotnet "${DOTNET:-}" "$(ver dotnet --version)"
check shellcheck "${SHELLCHECK:-}" "$(ver shellcheck --version | head -1; shellcheck --version 2>/dev/null | sed -n 's/^version: //p')"
check ruff "${RUFF:-}" "$(ver ruff --version)"
exit 0
