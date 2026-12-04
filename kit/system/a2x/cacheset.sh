#!/bin/bash
# Builds arm64 copies of the libraries named in cacheset.list from this Mac's own arm64e shared cache into
# /Library/NullMoth/cacheset, where the interpreter loads them in place of the Intel copies (Find My needs this:
# Swift values cross between its arm64 agent and these libraries, and the two architectures lay some out differently).
# Run at every start by a2x-keepalive.sh. It does nothing while the set matches the cache, the builder and the list;
# after an Apple update the cache changes and the set is built again. A set from another cache is never kept:
# its libraries sit at that cache's addresses.
set -u
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
CA=/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e
T=/usr/libexec/a2x/guestset
L=/usr/libexec/a2x/cacheset.list
D=/Library/NullMoth/cacheset
ST=/Library/NullMoth/cacheset.stamp
LOG=/var/log/a2x-cacheset.log
LOCK=/var/run/a2x-cacheset.lock
say() { printf '%s a2x-cacheset: %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" >> "$LOG"; }
mkdir "$LOCK" 2>/dev/null || exit 0
trap 'rmdir "$LOCK" 2>/dev/null' EXIT
if [ ! -x "$T" ] || [ ! -f "$L" ] || [ ! -f "$CA" ]; then say "skipped: builder, list or cache missing"; exit 0; fi
want="$("$T" --cache-uuid "$CA" 2>/dev/null) $(md5 -q "$T") $(md5 -q "$L")"
if [ -d "$D" ] && [ "$(cat "$ST" 2>/dev/null)" = "$want" ]; then exit 0; fi
tmp="$D.new"
rm -rf "$tmp"
if "$T" "$CA" "$L" "$tmp" >> "$LOG" 2>&1; then
    rm -rf "$D.old"
    [ -d "$D" ] && mv "$D" "$D.old"
    if mv "$tmp" "$D"; then
        printf '%s\n' "$want" > "$ST"; rm -rf "$D.old"; say "built for cache $want"
    else
        [ -d "$D.old" ] && mv "$D.old" "$D"; say "FAILED to move the new set in place"
    fi
else
    rm -rf "$tmp" "$D"; rm -f "$ST"
    say "FAILED to build the set (log above); the interpreter uses the Intel libraries"
fi
exit 0
