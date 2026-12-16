#!/bin/bash
# apply-patches.sh: applies the port's local changes to the upstream drm-kmod tree (patches/drm-kmod-*.patch).
# Idempotent: a patch that is already applied (its reverse applies cleanly) is skipped; one that applies to neither state
# stops the build and names itself, and changes nothing (git apply is all or nothing). The tree is read from cc.sh (K=),
# as tree-setup.sh does. The base commit each patch names is compared with the tree's HEAD and a difference is reported.
cd "$(dirname "$0")" || exit 1
K=$(sed -n 's/^K=//p' cc.sh | head -1)
D=$K/drm-kmod
[ -d "$D" ] || { echo "apply-patches: no drm-kmod tree at $D" >&2; exit 1; }
rc=0
for p in "$PWD"/patches/drm-kmod-*.patch; do
    [ -e "$p" ] || continue
    n=$(basename "$p")
    base=$(sed -n 's/^Base: .* at \([0-9a-f]\{40\}\) .*/\1/p' "$p" | head -1)
    head=$(git -C "$D" rev-parse HEAD 2>/dev/null)
    [ -n "$base" ] && [ -n "$head" ] && [ "$base" != "$head" ] && echo "apply-patches: $n was made on $base; the tree is at $head" >&2
    if git -C "$D" apply --check -R "$p" 2>/dev/null; then
        echo "apply-patches: $n already applied"
    elif git -C "$D" apply --check "$p" 2>/tmp/apply-patches.$$.log; then
        git -C "$D" apply "$p" && echo "apply-patches: $n applied" || rc=1
    else
        echo "apply-patches: $n applies neither forward nor in reverse to $D:" >&2
        head -5 /tmp/apply-patches.$$.log >&2
        rc=1
    fi
    rm -f /tmp/apply-patches.$$.log
done
exit $rc
