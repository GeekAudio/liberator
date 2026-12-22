#!/bin/bash
# cc-i915.sh <source.c> [extra flags]: compiles one drm-kmod i915 source for the macOS kernel (x86_64) through the
# FreeBSD-on-xnu layer (bsdcompat) and FreeBSD LinuxKPI. drm-kmod's GPL-only linuxkpi/gplv2 headers are NOT on the path.
X=${NMX_XKPI:-/opt/nullmoth/build/gpu-src/xkpi}   # the build copy of xkpi/; set NMX_XKPI to build elsewhere
K=/opt/nullmoth/build/gpu-src/kpi
L=$K/freebsd-src/sys/compat/linuxkpi
D=$K/drm-kmod
A=$D/drivers/gpu/drm/amd
SDK=$(xcrun --sdk macosx --show-sdk-path)
KF=$SDK/System/Library/Frameworks/Kernel.framework/Headers
src=$1; shift
case "$(basename "$src")" in nmx_*) TP=() ;; *) TP=(-Wno-sign-conversion -Wno-shorten-64-to-32 -Wno-implicit-int-conversion -Wno-implicit-int-conversion-on-negation
    -Wno-initializer-overrides -Wno-conditional-uninitialized -Wno-vla -Wno-deprecated-declarations -Wno-shadow
    -Wno-address-of-packed-member -Wno-gnu-folding-constant -Wno-default-const-init-var-unsafe -Wno-format
    -Wno-format-extra-args -Wno-gnu-variable-sized-type-not-at-end -Wno-incompatible-pointer-types
    -Wno-incompatible-pointer-types-discards-qualifiers -Wno-unused-value) ;; esac
# Third-party trees (LinuxKPI, drm-kmod, Linux, the SDK's Kernel.framework) after the port's own include directories are
# system include directories, in the same order as before, so their own warnings stay theirs; and every source that is
# not the port's own (nmx_*) is third-party upstream or a fork of it, compiled without the warnings listed in TP.
exec xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -ffile-prefix-map=/opt/nullmoth/build/gpu-src=/src -mkernel -nostdinc -std=gnu11 \
  -fno-builtin -fno-common -fno-strict-aliasing -fms-extensions -O2 -g0 \
  -Wno-pointer-sign -Wno-unused-parameter -Wno-microsoft-anon-tag -ferror-limit=80 \
  -D_KERNEL -DKERNEL -DKERNEL_PRIVATE -DLINUXKPI_VERSION=61400 -DNMXKPI=1 \
  -include $X/bsdcompat/include/nmxkpi_prelude.h \
  -include $L/common/include/linux/compiler_types.h -include $L/common/include/linux/kconfig.h -include $X/bsdcompat/include/nmxkpi_post.h \
  -I$X/override/include -I$X/bsdcompat/include -isystem $D/linuxkpi/bsd/include -isystem $L/common/include -isystem $L/dummy/include -isystem $X/fbroot \
  -isystem $D/include -isystem $D/include/drm -isystem $D/include/uapi -isystem $D/drivers/gpu/drm -isystem $D/drivers/gpu -isystem $D/drivers \
  -isystem $D/drivers/gpu/drm/i915 -isystem $D/drivers/gpu/drm/i915/display -isystem $D/drivers/gpu/drm/i915/gem -DI915 \
  $(grep -v "KBUILD_MODNAME\|PARAM_PREFIX\|/drm/amd" $X/amd.flags | sed -e "s/^-I/-isystem /" -e "s/^/ /" | tr "\n" " ") '-DKBUILD_MODNAME="i915kms"' -DLINUXKPI_PARAM_PREFIX=i915_ -DDRM_SYSCTL_PARAM_PREFIX=_i915kms -isystem $KF ${TP[@]+"${TP[@]}"} "$@" -c "$src" -o $X/obj-i915/$(basename "${src%.c}").o
