#!/bin/bash
# READ-ONLY. Dumps the x86_64 code of the native libraries the translated mds calls into, so the return-width
# scanner (tools/retwidth/retwidth2.py) can classify the real target bodies behind indirect-jump thunks.
# Writes only under /var/tmp/fdump. No restart, no kill, no install, no change to any system file.
# Usage: tools/corpus/fdump_natives.sh [image-path ...]    (default: SpotlightIndex plus every Spotlight/Metadata/Index/ServerInformation
#                                                    image the mds binary links)
# dyld_info reads images through the dyld shared cache, so a path that is not a file on disk still works on 27.
# Then on the laptop: scp the folder back, then
#   for f in fdump/*.txt; do python3 tools/retwidth/dyldinfo_to_fdump.py "$f"; done > natives.fdump
set -u
OUT=${FDUMP_OUT:-/var/tmp/fdump}   # the override exists so the test can run this against a fake dyld_info in a temp folder
DI=${DYLD_INFO:-/usr/bin/dyld_info}
[ -x "$DI" ] || { echo "no $DI on this machine: UNKNOWN, nothing dumped"; exit 2; }
mkdir -p "$OUT" || exit 2
MDS=/System/Library/Frameworks/CoreServices.framework/Frameworks/Metadata.framework/Support/mds
[ -e "$MDS" ] || MDS=/System/Library/Frameworks/CoreServices.framework/Versions/A/Frameworks/Metadata.framework/Versions/A/Support/mds
if [ $# -gt 0 ]; then IMGS=("$@"); else
  IMGS=(/System/Library/PrivateFrameworks/SpotlightIndex.framework/Versions/A/SpotlightIndex)
  while IFS= read -r l; do IMGS+=("$l"); done < <("$DI" -linked_dylibs "$MDS" 2>/dev/null | awk '/^[ \t]+\//{print $1}' | grep -Ei 'Spotlight|Metadata|Index|ServerInformation' | sort -u)
fi
echo "mds: $MDS" > "$OUT/MANIFEST.txt"; uname -mr >> "$OUT/MANIFEST.txt"
n=0; bad=0
for img in "${IMGS[@]}"; do
  b=$(basename "$img"); got=
  for arch in x86_64h x86_64; do
    "$DI" -arch $arch -section_bytes __TEXT __text "$img" > "$OUT/$b.$arch.txt" 2> "$OUT/$b.$arch.err"
    if [ -s "$OUT/$b.$arch.txt" ] && grep -q '^0x' "$OUT/$b.$arch.txt"; then
      "$DI" -arch $arch -exports "$img" > "$OUT/$b.$arch.exports.txt" 2>/dev/null
      "$DI" -arch $arch -function_starts "$img" > "$OUT/$b.$arch.starts.txt" 2>/dev/null
      # stubs + bind info: lets the scanner name a callee that lives in another image (a call to a stub is otherwise OUTCALL)
      "$DI" -arch $arch -segments "$img" > "$OUT/$b.$arch.segments.txt" 2>/dev/null
      "$DI" -arch $arch -section_bytes __TEXT __stubs "$img" > "$OUT/$b.$arch.stubs.txt" 2>/dev/null
      "$DI" -arch $arch -fixups "$img" > "$OUT/$b.$arch.fixups.txt" 2>/dev/null
      "$DI" -arch $arch -imports "$img" > "$OUT/$b.$arch.imports.txt" 2>/dev/null
      echo "$img $arch OK $(wc -c < "$OUT/$b.$arch.txt") bytes of dump" | tee -a "$OUT/MANIFEST.txt"; got=1; n=$((n+1)); break
    fi
    rm -f "$OUT/$b.$arch.txt"
  done
  [ -n "$got" ] || { echo "$img NOT DUMPED (see $OUT/$b.*.err)" | tee -a "$OUT/MANIFEST.txt"; bad=$((bad+1)); }
done
# ── stub targets: the x86 cache points every stub at a coalesced GOT slot holding the callee's address. Dump what is
# needed to read those slots and name the callees: (1) the linked-image closure of the dumped images (BFS over
# dyld_info -linked_dylibs, bounded at 200); (2) per closure image, its function starts and its __DATA_CONST/__AUTH_CONST
# section bytes (where GOT slots live); (3) every cache image's __TEXT range, to say which image an address is in.
CL="$OUT/closure"; mkdir -p "$CL/starts" "$CL/data" || exit 2
: > "$CL/seen.txt"; queue=("${IMGS[@]}"); qi=0
while [ $qi -lt ${#queue[@]} ] && [ $(wc -l < "$CL/seen.txt") -lt 200 ]; do
  cur="${queue[$qi]}"; qi=$((qi+1))
  grep -qxF "$cur" "$CL/seen.txt" && continue
  echo "$cur" >> "$CL/seen.txt"
  # direct dependencies of the dumped images, and the re-exports of libSystem (where libsystem_c, _malloc, _kernel ... live);
  # no further: a stub's callee is exported by a direct dependency or one of its re-exports
  case "$cur" in
    */libSystem*|*/libsystem*) ;;
    *) in_imgs=; for x in "${IMGS[@]}"; do [ "$x" = "$cur" ] && in_imgs=1; done; [ -n "$in_imgs" ] || continue ;;
  esac
  while IFS= read -r dep; do queue+=("$dep"); done < <("$DI" -arch x86_64h -linked_dylibs "$cur" 2>/dev/null | awk '/^[ \t]+\//{print $1}')
done
while IFS= read -r img; do
  b=$(echo "$img" | tr '/' '_')
  "$DI" -arch x86_64h -function_starts "$img" > "$CL/starts/$b.txt" 2>/dev/null
  "$DI" -arch x86_64h -segments "$img" 2>/dev/null | awk '
    /^[ \t]+0x[0-9A-Fa-f]+[ \t]+__[A-Z_]+[ \t]+[0-9]+KB/ {seg=$2; next}
    /^[ \t]+0x[0-9A-Fa-f]+[ \t]+__[a-z_]+[ \t]+[0-9]+[ \t]*$/ { if ((seg=="__DATA_CONST" || seg=="__AUTH_CONST") && $3+0 != 0) print seg, $2, $3 }' > "$CL/data/$b.sections"
  : > "$CL/data/$b.txt"
  # every const-data section of the dumped images; only the GOT/pointer sections of their dependencies (bounds the size)
  mine=; for x in "${IMGS[@]}"; do [ "$x" = "$img" ] && mine=1; done
  while read -r sg sc sz; do
    case "$sc" in *got*|*ptr*) ;; *) [ -n "$mine" ] || continue ;; esac
    "$DI" -arch x86_64h -section_bytes "$sg" "$sc" "$img" >> "$CL/data/$b.txt" 2>/dev/null
  done < "$CL/data/$b.sections"
done < "$CL/seen.txt"
"$DI" -arch x86_64h -all_dyld_cache -segments 2>/dev/null | awk '/^\//{img=$1} /^[ \t]+0x[0-9A-Fa-f]+[ \t]+__[A-Z_]+[ \t]+[0-9]+KB/{print img, $2, $1, $3}' > "$OUT/cache_segments.txt"
# libSystem's re-exported images do not show up in -linked_dylibs: take every /usr/lib/system image, libobjc, libc++ and libc++abi by path
for img in $(awk '$2=="__TEXT"{print $1}' "$OUT/cache_segments.txt" | grep -E '^/usr/lib/(system/|libobjc|libc\+\+|libSystem)' | sort -u); do
  b=$(echo "$img" | tr '/' '_')
  [ -s "$CL/starts/$b.txt" ] || "$DI" -arch x86_64h -function_starts "$img" > "$CL/starts/$b.txt" 2>/dev/null
done
# the coalesced GOT: slots every stub of the dumped images jumps through, owned by no image. Ranges were computed from the
# stub bytes of the 5 Spotlight images (min slot .. max slot + 8, rounded out): copied from the cache FILES in 1 MB pieces.
GR="$OUT/gotregion"; mkdir -p "$GR" || exit 2
HERE=$(cd "$(dirname "$0")" && pwd)
got_ok=0; got_bad=0
for r in "0x7ffa40000000 $((0xdc200))" "0x7ff840000000 $((0x11d9000))" "0x7ffd40000000 $((0xce000))"; do
  set -- $r; start=$(( $1 )); len=$2; off=0
  while [ $off -lt $len ]; do
    piece=$(( len - off < 1048576 ? len - off : 1048576 ))
    if bash "$HERE/cache_region.sh" $((start + off)) $piece "$GR/$(printf '%x' $((start + off))).bin" "${FDUMP_CACHE_DIR:-}" >/dev/null 2>&1; then got_ok=$((got_ok+1)); else got_bad=$((got_bad+1)); rm -f "$GR/$(printf '%x' $((start + off))).bin"; fi
    off=$((off + piece))
  done
done
echo "gotregion: $got_ok piece(s) copied, $got_bad not found" | tee -a "$OUT/MANIFEST.txt"
echo "closure: $(wc -l < "$CL/seen.txt") images; cache segment rows: $(wc -l < "$OUT/cache_segments.txt")" | tee -a "$OUT/MANIFEST.txt"
echo "dumped $n image(s), $bad failed. Folder: $OUT. A count of 0 is UNKNOWN, not clean."
[ $n -gt 0 ]
