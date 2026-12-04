#!/bin/bash
# Link census for the SOF host driver: do the "stubs" the compile census relied on only DECLARE things, or does the code need functions nothing provides?
# Compiles every SOF source to an object (sof-census.sh with OBJ_OUT, same flags, stubs in place), lists the undefined symbols, and diffs them against
# what the port provides: the objects/archives under the <provide> paths (LinuxKPI objects, xkpi lkobj) + the kernel export list. Missing symbols are
# printed grouped by subsystem (ASoC core, regmap, soundwire, IPC, ...). Controls: a planted undefined symbol must be reported, a provided one must not.
#
# usage (from <scratch>/b8-sof):
#   sof-link-census.sh <xkpi dir> <freebsd-src dir> <linux tree> <kernel-syms file> <provide path> [<provide path> ...]
#   kernel-syms = the port's kernel export list; provide = the xkpi lkobj dir (and any LinuxKPI object dir)
# <provide path> must include the bsdcompat objects too (FreeBSD kernel functions the kext already has: sx_*, pause_sbt, strstr, ...), or they read as missing.
# SOF_GROUPS='core intel amd xtensa' picks the source groups (as sof-census.sh). Only the scratch dir is written.
set -u
XK=${1:?xkpi dir}; FB=${2:?freebsd-src dir}; LX=${3:?linux tree}; KS=${4:?kernel syms file}; shift 4
[ $# -ge 1 ] || { echo "need at least one <provide path> (the xkpi lkobj dir)"; exit 2; }
[ -s "$KS" ] || { echo "kernel syms file $KS missing or empty"; exit 2; }
for p in "$@"; do [ -e "$p" ] || { echo "provide path $p does not exist"; exit 2; }; done
H=$(cd "$(dirname "$0")" && pwd); W=$PWD
OBJ_OUT=$W/objs bash "$H/sof-census.sh" "$XK" "$FB" "$LX" ${SOF_GROUPS:-core intel amd xtensa} > census-for-link.log 2>&1; rc=$?
grep -E "FINAL PASS|^objects:|control failed" census-for-link.log
[ $rc = 0 ] || { echo "the compile census did not finish (rc $rc); see $W/census-for-link.log"; exit $rc; }
args=(--objs "$W/objs" --mode sof --syms "$KS" --out "$W/link-out")
for p in "$@"; do args+=(--provide "$p"); done
python3 "$H/link-census.py" --selftest > /dev/null || { echo "link-census.py selftest failed"; exit 2; }
python3 "$H/link-census.py" "${args[@]}"
