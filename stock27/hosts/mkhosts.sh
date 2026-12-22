#!/bin/bash
# mkhosts.sh <unsigned a2xhost-mac> <key tool> <keys.txt> <out dir>: one host copy per distinct entitlement set,
# signed with that set (the app-sandbox key is renamed, as in the general host). A copy that cannot run
# /usr/bin/true is removed, so its programs keep the general host.
SRC=$1; T=$2; K=$3; H=$4; ok=0; bad=0
mkdir -p "$H" && chown root:wheel "$H" && chmod 755 "$H" || exit 1
sort -u -k1,1 "$K" | while read -r key path; do
  d=$H/$key; [ -x "$d/a2xhost-mac" ] && continue
  mkdir -p "$d" && cp "$SRC" "$d/a2xhost-mac" || continue
  "$T" -x "$path" | sed 's|<key>com.apple.security.app-sandbox</key>|<key> com.apple.security.app-sandbox</key>|' > "$d/ent.plist"
  if [ -s "$d/ent.plist" ]; then codesign -f -s - -i .a2xhost-mac --entitlements "$d/ent.plist" "$d/a2xhost-mac" >/dev/null 2>&1
  else codesign -f -s - -i .a2xhost-mac "$d/a2xhost-mac" >/dev/null 2>&1; fi
  rc=$?; [ $rc -eq 0 ] && { "$d/a2xhost-mac" /usr/bin/true >/dev/null 2>&1; rc=$?; }
  if [ $rc -ne 0 ]; then rm -rf "$d"; echo "refused $key $path" >> "$H/../hosts.refused"; fi
done
chown -R root:wheel "$H"; chmod -R go-w "$H"
echo "made $(ls "$H" | wc -l | tr -d ' ') refused $(wc -l < "$H/../hosts.refused" 2>/dev/null | tr -d ' ')" > "$H/../hosts.made"
