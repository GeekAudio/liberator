#!/bin/bash
# READ-ONLY. Copies a virtual-address range out of the dyld shared cache FILES (the coalesced GOT that cache stubs jump
# through is owned by no image, so dyld_info -section_bytes cannot reach it). Writes only OUT.
# Usage: cache_region.sh START_HEX LEN_BYTES OUT [CACHE_DIR]   e.g. cache_region.sh 0x7ffa40000000 901000 /var/tmp/fdump/r1.bin
# Needs the cache header's mapping table: u32 mappingOffset @0x10, u32 mappingCount @0x14, then 32-byte rows
# {u64 address, u64 size, u64 fileOffset, u32 maxProt, u32 initProt}. Every cache file (main + sub-caches) is tried; the
# first whose mapping holds the whole range wins. Prints "FILE addr size fileoff" on success, exits 1 and says so otherwise.
set -u
START=$(( $1 )); LEN=$2; OUT=$3
DIR=${4:-}
if [ -z "$DIR" ]; then
  for d in /System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld /System/Cryptexes/OS/System/Library/dyld /System/Library/dyld; do
    ls "$d"/dyld_shared_cache_x86_64* >/dev/null 2>&1 && { DIR=$d; break; }
  done
fi
[ -n "$DIR" ] || { echo "cache_region: no directory with dyld_shared_cache_x86_64* files (an arm64e-only directory is refused)"; exit 1; }
for f in "$DIR"/dyld_shared_cache_x86_64*; do
  case "$f" in *.map|*.atlas|*.symbols) continue ;; esac   # .dylddata holds the DATA mappings: it must be searched
  [ -f "$f" ] || continue
  read -r moff mcount < <(od -An -tu4 -j16 -N8 "$f" 2>/dev/null)
  [ -n "${mcount:-}" ] && [ "$mcount" -gt 0 ] && [ "$mcount" -le 64 ] || continue
  k=0
  while [ $k -lt "$mcount" ]; do
    o=$((moff + 32*k))   # three single-value od calls: BSD od has no -w, and a 24-byte read wraps onto several lines
    addr=$(od -An -tu8 -j $o -N8 "$f" | tr -d ' '); size=$(od -An -tu8 -j $((o+8)) -N8 "$f" | tr -d ' '); foff=$(od -An -tu8 -j $((o+16)) -N8 "$f" | tr -d ' ')
    [ -n "$addr" ] && [ -n "$size" ] && [ -n "$foff" ] || { k=$((k+1)); continue; }
    if [ "$START" -ge "$addr" ] && [ $((START + LEN)) -le $((addr + size)) ]; then
      tail -c +$((foff + START - addr + 1)) "$f" | head -c "$LEN" > "$OUT"
      echo "$f $addr $size $foff"
      exit 0
    fi
    k=$((k+1))
  done
done
echo "cache_region: no mapping holds $1 +$LEN in $DIR"; exit 1
