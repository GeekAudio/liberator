#!/bin/bash
# tree-setup.sh: makes the build copy of xkpi/ self-contained. The compile scripts reach three upstream trees through
# links that earlier builds made by hand and no script created, so a clean checkout could not build:
#   fbroot/compat/linuxkpi, fbroot/contrib/dev/acpica   FreeBSD's LinuxKPI and ACPICA, found by their FreeBSD paths
#   i915                                                 drm-kmod's i915 directory (the xe display code includes it)
#   obj-xe/gen/uapi                                      Linux 6.14's uapi headers (xe includes <uapi/drm/xe_drm.h>)
# The trees are read from the scripts themselves (K= in cc.sh, V= in cc-xe.sh), so there is one place to change them.
# Prints each tree's git commit (or says it is not a checkout) and stops if a tree is missing.
cd "$(dirname "$0")" || exit 1
X=$PWD
K=$(sed -n 's/^K=//p' cc.sh | head -1)
V=$(sed -n 's/^V=//p' cc-xe.sh | head -1)
rc=0
for t in "$K/freebsd-src/sys/compat/linuxkpi" "$K/freebsd-src/sys/contrib/dev/acpica" "$K/drm-kmod/drivers/gpu/drm/i915" \
         "$V/include/uapi/drm/xe_drm.h"; do
    [ -e "$t" ] || { echo "tree-setup: missing $t" >&2; rc=1; }
done
[ $rc -eq 0 ] || exit 1
mkdir -p fbroot/compat fbroot/contrib/dev obj-xe/gen
ln -sfn "$K/freebsd-src/sys/compat/linuxkpi" fbroot/compat/linuxkpi
[ -d fbroot/contrib/dev/acpica ] && [ ! -L fbroot/contrib/dev/acpica ] || ln -sfn "$K/freebsd-src/sys/contrib/dev/acpica" fbroot/contrib/dev/acpica   # a real copy (below) stays
ln -sfn "$K/drm-kmod/drivers/gpu/drm/i915" i915
ln -sfn "$V/include/uapi" obj-xe/gen/uapi
for t in "$K/drm-kmod" "$K/freebsd-src" "$V"; do
    c=$(git -C "$t" rev-parse HEAD 2>/dev/null) && echo "tree-setup: $t at $c" || echo "tree-setup: $t is not a git checkout"
done
# the port's own changes to drm-kmod (patches/drm-kmod-*.patch), applied once
./apply-patches.sh || exit 1
# nouveau (NMX_NOUVEAU=0 skips it): the struct members it reads that LinuxKPI lacks. They change shared struct layouts (pci_dev), so they
# must be in the headers BEFORE anything is compiled, not only before nouveau. ACPICA's header sits behind a symlink into the shared
# FreeBSD tree: replaced by a copy in this build copy so the edit never reaches the shared tree.
if [ "${NMX_NOUVEAU:-auto}" != 0 ]; then
    if [ -L fbroot/contrib/dev/acpica ]; then
        t=$(readlink fbroot/contrib/dev/acpica); rm fbroot/contrib/dev/acpica; cp -R "$t" fbroot/contrib/dev/acpica || exit 1
    fi
    /opt/homebrew/bin/python3 fork_nouveau_members.py "$X" || exit 1
fi
