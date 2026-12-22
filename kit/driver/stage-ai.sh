#!/bin/bash
# stage-ai.sh <driver package folder> <Hackintosh-cuda-vX.Y.Z.zip>: puts Local AI (Hackintosh-cuda by GeekAudio, bundled
# with the author's permission) into a made kit's driver package, the way the NVIDIA driver's package/stage_ai.sh puts it
# into the driver's package tree: the zip goes in ai/ as it is, never unpacked or changed, and ai_install.sh gets the
# zip's SHA-256 pinned in, so the installer and the per-user step refuse any other file. Run when the kit is made, from
# this folder of the source tree; install-driver.sh --local-ai then stages the two on macOS 27. The kit's own pin covers
# the whole archive, so the driver's SHA256SUMS step has no counterpart here.
set -euo pipefail
ROOT=${1:?driver package folder}; ZIP=${2:?Hackintosh-cuda zip}
HERE=$(cd "$(dirname "$0")" && pwd)
NAME=$(basename "$ZIP" .zip)
WANT=$(sed -n 's/^NAME=//p' "$HERE/ai_install.sh" | head -n 1)
[ "$NAME" = "$WANT" ] || { echo "STOP: ai_install.sh expects $WANT.zip, got $NAME.zip"; exit 1; }
[ -f "$ROOT/install-driver.sh" ] || { echo "STOP: $ROOT is not a driver package (no install-driver.sh)"; exit 1; }
grep -q '^ZIP_SHA=@AI_ZIP_SHA256@$' "$HERE/ai_install.sh" || { echo "STOP: $HERE/ai_install.sh is not the unpinned original"; exit 1; }
/usr/bin/unzip -tq "$ZIP" >/dev/null || { echo "STOP: $ZIP is not a readable zip"; exit 1; }
LISTING=$(/usr/bin/unzip -l "$ZIP")
grep -q "$NAME/LICENSE\$" <<<"$LISTING" || { echo "STOP: $ZIP has no LICENSE (credit and licence must ship with it)"; exit 1; }
SHA=$(shasum -a 256 "$ZIP" | cut -d' ' -f1)
mkdir -p "$ROOT/ai"
cp "$ZIP" "$ROOT/ai/$NAME.zip"
sed "s/@AI_ZIP_SHA256@/$SHA/" "$HERE/ai_install.sh" > "$ROOT/ai_install.sh"
chmod 755 "$ROOT/ai_install.sh"; chmod 644 "$ROOT/ai/$NAME.zip"
grep -q "^ZIP_SHA=$SHA$" "$ROOT/ai_install.sh" || { echo "STOP: the SHA-256 pin did not land in ai_install.sh"; exit 1; }
cmp -s "$ZIP" "$ROOT/ai/$NAME.zip" || { echo "STOP: the copied zip differs from $ZIP"; exit 1; }
echo "staged Local AI $NAME ${SHA:0:8} in $ROOT"
