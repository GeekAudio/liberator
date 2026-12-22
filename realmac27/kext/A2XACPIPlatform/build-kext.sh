#!/bin/bash
# build-kext.sh - build A2XACPIPlatform.kext (ACPICA + OS layer + platform expert) for the macOS 27 x86_64 kernel.
# Needs libacpica.a from build-acpica.sh. Output: out/A2XACPIPlatform.kext. Exit != 0 on any failure.
set -euo pipefail
A=$(cd "$(dirname "$0")" && pwd); cd "$A"
# Kernel headers: the stock 27.2 SDK of the reference Mac (the default), or SDK27_KERNEL_HEADERS. The 27.2 SDK's
# RootDomain.h uses three IOPMDriverAssertion typedefs it no longer declares; port/rootdomain_types.h declares them as
# xnu does and is force-included (it used to need a 26.5 SDK with 27's IOKit/pci instead).
K=${SDK27_KERNEL_HEADERS:-$(xcrun --sdk macosx --show-sdk-path)/System/Library/Frameworks/Kernel.framework/Headers}
# The kernel headers go in with -isystem: they are the SDK's, so warnings inside them (IOPCIDevice.h and IOPCIBridge.h
# mark some overriding virtuals override and not others) are not this driver's; the driver's own code keeps -Wall.
# No header name in acpica/source/include exists in the kernel headers, so the later search position changes nothing.
# Every object and the link target macOS 27.0, the only system this platform driver runs on; with no version the
# link defaulted to 26.0 and ld warned that the SDK's libkmod objects (26.5) were newer.
MINOS=27.0
CXX=(xcrun clang++ -arch x86_64 -mmacosx-version-min=$MINOS -mkernel -fapple-kext -nostdinc -std=gnu++17 -O2 -DKERNEL -DACPI_XNU_KERNEL
     -include "$A/port/rootdomain_types.h" -isystem "$K" -I"$A/acpica/source/include" -Wall -Wno-unused-parameter -Wno-extern-c-compat -Wno-macro-redefined)
CC=(xcrun clang -arch x86_64 -mmacosx-version-min=$MINOS -mkernel -nostdinc -O2 -DKERNEL -isystem "$K")

[ -f libacpica.a ] || { echo "libacpica.a missing: run build-acpica.sh"; exit 1; }
mkdir -p kobj out
# confollow.h arms (incl. negative controls: the old policies must fail them) gate the build.
xcrun clang -O1 -Wall -Iport port/confollow_selftest.c -o kobj/confollow_selftest
kobj/confollow_selftest > kobj/confollow_selftest.log || { cat kobj/confollow_selftest.log; echo "confollow selftest FAILED"; exit 1; }
tail -1 kobj/confollow_selftest.log
xcrun clang -O1 -Wall -Iport port/msidest_selftest.c -o kobj/msidest_selftest
kobj/msidest_selftest > kobj/msidest_selftest.log || { cat kobj/msidest_selftest.log; echo "msidest selftest FAILED"; exit 1; }
tail -1 kobj/msidest_selftest.log
"${CXX[@]}" -c port/osxnu.cpp  -o kobj/osxnu.o
"${CXX[@]}" -c port/expert.cpp -o kobj/expert.o
"${CXX[@]}" -c port/events.cpp -o kobj/events.o
"${CXX[@]}" -c port/cpuint.cpp -o kobj/cpuint.o
"${CXX[@]}" -c port/pcibridge.cpp -o kobj/pcibridge.o
"${CXX[@]}" -c port/buttons.cpp -o kobj/buttons.o
"${CXX[@]}" -c port/crumb.cpp -o kobj/crumb.o
"${CXX[@]}" -c port/devprops.cpp -o kobj/devprops.o
"${CXX[@]}" -c port/vtdmap.cpp -o kobj/vtdmap.o
"${CXX[@]}" -c port/s3.cpp -o kobj/s3.o
"${CXX[@]}" -c port/xhciroute.cpp -o kobj/xhciroute.o
# The private IOCPU / IOCPUInterruptController declarations must match the kernel slots it calls.
"${CXX[@]}" -include IOKit/IOPlatformExpert.h -c port/vtcheck.cpp -o kobj/vtcheck.o
VT=$(xcrun llvm-objdump -d kobj/vtcheck.o)
for want in "a2x_vt_cpunum 0x8a0" "a2x_vt_handle 0x888" "a2x_vt_regctl 0x900"; do
    set -- $want
    echo "$VT" | awk -v f="<_$1>:" '$0 ~ f {on=1; next} /^$/ {on=0} on' | grep -qE "[[:space:]*]$2\(%" \
        || { echo "vtable slot mismatch: $1 is not $2"; exit 1; }
done
cat > kobj/info.c <<'EOF'
#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *ki, void *data);
extern kern_return_t _stop(kmod_info_t *ki, void *data);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL(net.arm2x86.platform.ACPIPlatform, "1.0.0", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
EOF
"${CC[@]}" -c kobj/info.c -o kobj/info.o

B=out/A2XACPIPlatform.kext
rm -rf "$B"; mkdir -p "$B/Contents/MacOS"
xcrun clang++ -arch x86_64 -mmacosx-version-min=$MINOS -Xlinker -kext -nostdlib -Xlinker -export_dynamic \
    kobj/info.o kobj/expert.o kobj/events.o kobj/cpuint.o kobj/pcibridge.o kobj/buttons.o kobj/crumb.o kobj/devprops.o kobj/vtdmap.o kobj/s3.o kobj/xhciroute.o kobj/osxnu.o -Wl,-force_load,libacpica.a -lkmodc++ -lkmod -lcc_kext \
    -o "$B/Contents/MacOS/A2XACPIPlatform"
cp port/Info.plist "$B/Contents/Info.plist"
plutil -lint "$B/Contents/Info.plist" >/dev/null
codesign -f -s - "$B" 2>/dev/null
echo "built $B $(stat -f %z "$B/Contents/MacOS/A2XACPIPlatform") bytes"
