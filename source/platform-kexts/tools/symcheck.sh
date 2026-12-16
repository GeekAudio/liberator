#!/bin/sh
# symcheck.sh <KDK Library dir> <build dir>
# Every undefined symbol of each kext must be exported by the 27 x86_64 kernel
# or a 27 KDK kext. Control 1: a known-good KDK kext must resolve fully.
# Control 2: a deliberately broken kext (references a nonexistent symbol) must FAIL.
KDK=$1; B=$2; KX=$KDK/Extensions; KERN=$KDK/Kernels/kernel
KEXT_SYMS=$(mktemp); nm -arch x86_64 -gU $KERN | awk '{print $NF}' | sort -u > $KEXT_SYMS
rc=0
run() { kextlibs -repository "$KX" -undef-symbols -all-symbols "$1" 2>&1 | grep -v ' in /\|has no Info.plist'; }
echo "== control 1: KDK AppleFileSystemDriver (expect no unresolved)"
out=$(run "$KX/AppleFileSystemDriver.kext"); echo "$out" | grep -q "not found in any library" && { echo "CONTROL1 FAIL"; rc=1; } || echo "CONTROL1 ok"
echo "$out" | tail -4
echo "== control 2: broken kext (expect unresolved)"
T=$(mktemp -d); mkdir -p $T/bad.kext/Contents/MacOS
cp "$(dirname $0)/../efiruntime/Info.plist" $T/bad.kext/Contents/Info.plist
printf 'extern void a2x_no_such_symbol_xyz(void); void a2x_use(void){a2x_no_such_symbol_xyz();}\n' > $T/b.c
clang -arch x86_64 -mkernel -fno-builtin -c $T/b.c -o $T/b.o &&
clang -arch x86_64 -Xlinker -kext -nostdlib -Xlinker -undefined -Xlinker dynamic_lookup -o $T/bad.kext/Contents/MacOS/a2x_efiruntime $T/b.o 2>/dev/null
out=$(run $T/bad.kext); echo "$out" | grep -q "a2x_no_such_symbol_xyz" && echo "CONTROL2 ok (flagged)" || { echo "CONTROL2 FAIL (not flagged)"; rc=1; }
echo "$out" | tail -4
for k in efiruntime efinvram smbios; do
  echo "== $k"; o=$(run $B/$k.kext); echo "$o"
  # second stage: symbols in no KPI export set must at least be external symbols of the kernel
  for sym in $(echo "$o" | awk '/not found in any library/{f=1;next} f&&/^\t/{print $1} /^$/{f=0}'); do
    if grep -qx -- "$sym" $KEXT_SYMS; then echo "    KERNEL-ONLY (exported by the kernel, in no KPI set): $sym"
    else echo "    UNRESOLVED ANYWHERE: $sym"; rc=1; fi
  done
done
rm -f $KEXT_SYMS
[ $rc = 0 ] && echo "SYMCHECK PASS" || echo "SYMCHECK FAIL"
rm -rf $T
exit $rc
