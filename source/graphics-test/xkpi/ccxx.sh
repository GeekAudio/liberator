#!/bin/bash
# ccxx.sh <source.cpp>: compiles one IOKit-side file of the port with Apple's Kernel.framework headers only
X=${NMX_XKPI:-/opt/nullmoth/build/gpu-src/xkpi}   # the build copy of xkpi/; set NMX_XKPI to build elsewhere
SDK=$(xcrun --sdk macosx --show-sdk-path)
KF=$SDK/System/Library/Frameworks/Kernel.framework/Headers
mkdir -p $X/xnuobj
# nmxxnu/ holds the two boundary headers for the IOKit side (which must not see the FreeBSD include tree); they are
# copies of bsdcompat/include's, refreshed here so a declaration added there always reaches the C++ side
cp -p $X/bsdcompat/include/nmx_port.h $X/bsdcompat/include/nmx_xnu.h $X/bsdcompat/include/nmx_fb_modes.h $X/bsdcompat/include/nmx_fb_gamma.h $X/bsdcompat/include/nmx_fb_slots.h $X/bsdcompat/include/nmx_edid.h $X/bsdcompat/include/nmx_sensors.h $X/bsdcompat/include/nmx_hdr.h $X/bsdcompat/include/nmx_brightness.h $X/bsdcompat/include/nmx_wake_policy.h $X/bsdcompat/include/nmx_freq_floor.h $X/bsdcompat/include/nmx_intel_route.h $X/bsdcompat/include/nmxxnu/
exec xcrun clang++ -arch x86_64 -mmacosx-version-min=15.0 -ffile-prefix-map=/opt/nullmoth/build/gpu-src=/src -mkernel -fapple-kext -nostdinc -isysroot "$SDK" -I"$KF" \
  -I$X/bsdcompat/include/nmxxnu -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
  -std=c++17 -fno-rtti -fno-exceptions -fno-builtin -fno-common -O2 -g0 -Wall -Wno-unused-parameter \
  -Wno-deprecated-declarations -Wno-inconsistent-missing-override ${NMX_CXXFLAGS:-} -c "$1" -o ${NMX_OBJ:-$X/xnuobj/$(basename "${1%.cpp}").o}
