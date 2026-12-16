#!/bin/bash
# cc.sh <source.c> [extra flags]: compiles one drm-kmod source for the macOS kernel (x86_64) through the
# FreeBSD-on-xnu layer (bsdcompat) and FreeBSD LinuxKPI. drm-kmod's GPL-only linuxkpi/gplv2 headers are NOT on the path.
X=${NMX_XKPI:-/opt/nullmoth/build/gpu-src/xkpi}   # the build copy of xkpi/; set NMX_XKPI to build elsewhere
K=/opt/nullmoth/build/gpu-src/kpi
L=$K/freebsd-src/sys/compat/linuxkpi
D=$K/drm-kmod
A=$D/drivers/gpu/drm/amd
SDK=$(xcrun --sdk macosx --show-sdk-path)
KF=$SDK/System/Library/Frameworks/Kernel.framework/Headers
src=$1; shift
# Third-party trees (LinuxKPI, drm-kmod, the SDK's Kernel.framework) are system include directories, in the same
# order as before after the port's own two, so their own warnings stay theirs; the port's headers and sources are checked.
exec xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -ffile-prefix-map=/opt/nullmoth/build/gpu-src=/src -mkernel -nostdinc -std=gnu11 \
  -fno-builtin -fno-common -fno-strict-aliasing -fms-extensions -O2 -g0 \
  -Wno-pointer-sign -Wno-unused-parameter -Wno-microsoft-anon-tag -ferror-limit=80 \
  -D_KERNEL -DKERNEL -DKERNEL_PRIVATE -DLINUXKPI_VERSION=61400 -DNMXKPI=1 \
  -include $X/bsdcompat/include/nmxkpi_prelude.h \
  -include $L/common/include/linux/compiler_types.h -include $L/common/include/linux/kconfig.h -include $X/bsdcompat/include/nmxkpi_post.h \
  -I$X/override/include -I$X/bsdcompat/include -isystem $D/linuxkpi/bsd/include -isystem $L/common/include -isystem $L/dummy/include -isystem $X/fbroot \
  -isystem $D/include -isystem $D/include/drm -isystem $D/include/uapi -isystem $D/drivers/gpu/drm -isystem $D/drivers/gpu -isystem $D/drivers \
  -isystem $A/amdgpu -isystem $A/include -isystem $A/include/asic_reg -isystem $A/acp/include -isystem $A/pm/inc -isystem $A/pm/swsmu/inc -isystem $A/pm/swsmu \
  -isystem $A/pm/powerplay/inc -isystem $A/pm/legacy-dpm -isystem $A/amdxcp -isystem $A/display -isystem $A/display/include -isystem $A/display/modules/inc -isystem $A/display/dc -isystem $A/display/amdgpu_dm -isystem $A/amdkfd \
  $(sed -e "s/^-I/-isystem /" -e "s/^/ /" $X/amd.flags | tr "\n" " ") -isystem $KF "$@" -c "$src" -o ${NMX_OBJ:-$X/srcobj/$(basename "${src%.c}").o}
