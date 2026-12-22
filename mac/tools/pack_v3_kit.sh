#!/bin/bash
# pack_v3_kit.sh <kit folder> <tag> <out folder> - makes the one archive of a v3 kit and the pin the app is built with.
# The archive holds the folder as v3-kit/, plain files and folders only, in sorted order with fixed owner and times,
# so the same kit always gives the same archive. Prints the pin (name, tag, size, sha256) and writes it as v3-kit.pin.
set -eu
KIT=${1:?kit folder}; TAG=${2:?release tag, e.g. v3.0.0-beta.1}; OUT=${3:?out folder}
[ -f "$KIT/v3-kit.json" ] || { echo "STOP $KIT holds no v3-kit.json"; exit 1; }
[ -z "$(find "$KIT" -type l -print | head -n 1)" ] || { echo "STOP the kit holds a link"; exit 1; }
# Every MD5SUMS in the kit must describe its folder exactly: each listed file present with that sum, and no file of
# the folder left out. The kit's installers check their files against these lists on the Mac and stop on any
# difference, so a list that was not remade after an edit gives a kit that refuses to install everywhere.
md5bad=$(find "$KIT" -name MD5SUMS -type f -print | while IFS= read -r m; do
  d=$(dirname "$m")
  while read -r sum path; do
    [ -f "$d/$path" ] || { echo "missing ${d#$KIT/}/${path#./}"; continue; }
    [ "$(md5 -q "$d/$path")" = "$sum" ] || echo "changed ${d#$KIT/}/${path#./}"
  done < "$m"
  (cd "$d" && find . -type f ! -name MD5SUMS ! -name .DS_Store -print) | while IFS= read -r f; do
    grep -qxF -- "$f" <(sed 's/^[0-9a-f]*  //' "$m") || echo "unlisted ${d#$KIT/}/${f#./}"
  done
done)
[ -z "$md5bad" ] || { echo "STOP an MD5SUMS in the kit does not match its folder:"; printf '%s\n' "$md5bad" | sed 's/^/  /'; exit 1; }
# Every bundle, app or framework that holds a program must be signed, and every signed one must verify. macOS checks them when they load: a plugin whose seal names a
# library that was replaced after signing got WindowServer killed for code signing, and the desktop never came up.
# Kexts are left out: the boot loader injects them, and their signatures are not checked there.
sigbad=$(find "$KIT" \( -name '*.bundle' -o -name '*.app' -o -name '*.framework' \) -type d -prune -print | while IFS= read -r b; do
  if ! codesign -d "$b" >/dev/null 2>&1; then
    # No signature at all. That is fine for a bundle of data; one that holds a program had its seal taken off, and
    # passing over it was how a stripped plugin could be packed unseen.
    if find "$b" -type f -exec file {} + 2>/dev/null | grep -q 'Mach-O'; then echo "${b#$KIT/}: holds a program and is not signed"; fi
    continue
  fi
  codesign --verify --strict "$b" >/dev/null 2>&1 || echo "${b#$KIT/}: $(codesign --verify --strict "$b" 2>&1 | tail -n 1 | sed "s|$KIT/||g")"; done)
[ -z "$sigbad" ] || { echo "STOP a bundle in the kit is not signed or does not verify:"; printf '%s\n' "$sigbad" | sed 's/^/  /'; exit 1; }
# Every kext the manifest names must be in the kit. The repository's kit/v3-kit.json is not the shipped one (it names
# a kext the kit replaces with its own), and a kit packed with it installs a start-up list that cannot be met.
namebad=$(/usr/bin/python3 -I - "$KIT" <<'PY'
import json, os, sys
kit = sys.argv[1]
for k in json.load(open(os.path.join(kit, "v3-kit.json"))).get("kexts") or []:
    if not os.path.isdir(os.path.join(kit, "Kexts", k["name"])):
        print(k["name"])
PY
) || { echo "STOP the kit's v3-kit.json could not be read"; exit 1; }
[ -z "$namebad" ] || { echo "STOP v3-kit.json names a kext the kit does not hold:"; printf '%s\n' "$namebad" | sed 's/^/  /'; exit 1; }
case "$TAG" in *[!A-Za-z0-9._-]*) echo "STOP the tag may hold letters, digits, dot, dash and underscore only"; exit 1;; esac
mkdir -p "$OUT"; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir "$W/v3-kit"; (cd "$KIT" && tar -cf - .) | (cd "$W/v3-kit" && tar -xf -)
find "$W/v3-kit" -name .DS_Store -delete; find "$W/v3-kit" -exec touch -h -t 202601010000 {} +
NAME="nullmoth-v3-kit-${TAG#v}.tar.gz"
(cd "$W" && find v3-kit -print | LC_ALL=C sort > "$W/order" && COPYFILE_DISABLE=1 tar --no-recursion --uid 0 --gid 0 --uname root --gname wheel --no-xattrs --no-mac-metadata -cf "$W/kit.tar" -T "$W/order") || { echo "STOP the archive could not be written"; exit 1; }
# Two steps, each checked: in a pipe only gzip's status was read, and a tar that failed still gave an archive and a pin.
gzip -n -9 < "$W/kit.tar" > "$OUT/$NAME" || { echo "STOP the archive could not be compressed"; exit 1; }
rm -f "$W/kit.tar"
SIZE=$(stat -f '%z' "$OUT/$NAME"); SHA=$(shasum -a 256 "$OUT/$NAME" | awk '{print $1}')
printf 'name %s\ntag %s\nsize %s\nsha256 %s\n' "$NAME" "$TAG" "$SIZE" "$SHA" | tee "$OUT/v3-kit.pin"
