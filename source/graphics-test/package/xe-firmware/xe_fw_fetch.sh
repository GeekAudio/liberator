#!/bin/bash
# xe_fw_fetch.sh --dest DIR [--only mtl|lnl] [--installed DIR]
#
# Puts the GuC, HuC, GSC and display (DMC) firmware xe needs for Meteor Lake / Arrow Lake / Lunar Lake under DIR with
# their Linux names (DIR/i915/..., DIR/xe/...), which is where the kext reads them (/Library/NullMoth/firmware, see
# xkpi/xnu/nmx_platform.cpp FIRMWARE_ROOT). The files are Intel's, unmodified, from linux-firmware at one pinned commit;
# the package does not carry them. Every file is checked against its pinned SHA-256 before it is kept.
# Same shape as package/dmc_fetch.sh: reuse a matching earlier install, else download; nothing partial is left behind.
#
# Exit 0 and "XEFW_OK <dir>" when DIR holds every verified file of the set; anything else exits 1 after saying why.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/xe_fw_pins.sh" || exit 2
INSTALLED=/Library/NullMoth/firmware
ONLY=all
CURL_PROTO='=https'
if [ "$(id -u)" != 0 ] && [ -n "${XEFW_TEST_PINS:-}" ]; then . "$XEFW_TEST_PINS" || exit 2; fi
DEST=""
while [ $# -gt 0 ]; do
  case "$1" in
    --dest) shift; DEST=${1:-};;
    --only) shift; ONLY=${1:-};;
    --installed) shift; INSTALLED=${1:-};;
    *) echo "usage: xe_fw_fetch.sh --dest DIR [--only mtl|lnl] [--installed DIR]" >&2; exit 2;;
  esac; shift
done
[ -n "$DEST" ] || { echo "usage: xe_fw_fetch.sh --dest DIR [--only mtl|lnl] [--installed DIR]" >&2; exit 2; }
case "$ONLY" in mtl) SET="$FILES_MTL";; lnl) SET="$FILES_LNL";; all) SET="$FILES_MTL $FILES_LNL";; *) echo "--only mtl|lnl" >&2; exit 2;; esac
SET="$SET $LICENSES"
T=""
cleanup() { [ -z "$T" ] || rm -rf "$T"; }
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
sha_of() { /usr/bin/shasum -a 256 "$1" 2>/dev/null | cut -d' ' -f1; }
fail() { echo "   STOP: $*" >&2; echo "   Nothing was installed. xe needs the GuC file of this GPU to start; HuC, GSC and DMC add media and display power features." >&2; exit 1; }
all_ok_in() { local f; for f in $SET; do [ -f "$1/$f" ] && [ "$(sha_of "$1/$f")" = "$(xe_fw_sha "$f")" ] || return 1; done; return 0; }

if [ "$INSTALLED" != "$DEST" ] && all_ok_in "$INSTALLED"; then
  for f in $SET; do mkdir -p "$DEST/$(dirname "$f")" && cp -p "$INSTALLED/$f" "$DEST/$f" || fail "cannot copy $f"; done
  echo "XEFW_OK $DEST (reused from $INSTALLED)"; exit 0
fi
all_ok_in "$DEST" && { echo "XEFW_OK $DEST (already in place)"; exit 0; }

T=$(mktemp -d "${TMPDIR:-/tmp}/xefw.XXXXXX") || fail "no temporary folder"
for f in $SET; do
  mkdir -p "$T/$(dirname "$f")" || fail "no temporary folder"
  /usr/bin/curl --proto "$CURL_PROTO" --tlsv1.2 -fsSL -m 180 -o "$T/$f" "$BASE/$f?id=$COMMIT" || fail "could not download $f"
  [ "$(sha_of "$T/$f")" = "$(xe_fw_sha "$f")" ] || fail "$f does not match its pinned SHA-256; it was not kept"
done
for f in $SET; do mkdir -p "$DEST/$(dirname "$f")" && mv "$T/$f" "$DEST/$f" || fail "cannot place $f"; done
echo "XEFW_OK $DEST"
