#!/bin/bash
# check_userland_relocation.sh <userland-dir> <opencl-bundle-dir>: proves the userland resolves wherever it is installed, by running x86_64 code
# (Rosetta on an Apple silicon build Mac): the directories are copied to a fresh place nobody built in, no DYLD_* variable is set, and
#   - the ICD libraries are opened by path, as the plugin does, and export the ICD entry point (their libdrm dependencies resolve beside them);
#   - the Vulkan loader opens and exports vkGetInstanceProcAddr and vkGetDeviceProcAddr, the only symbols Zink, libnmxvt and the plugin take from it;
#   - a library with the OpenCL bundle's rpaths, placed in the bundle, resolves @rpath/libvulkan.1.dylib the way Zink asks for it.
# Prints one line per check; exit 1 on the first failure.
set -euo pipefail
U=$(cd "$1" && pwd); O=$(cd "$2" && pwd)
T=$(mktemp -d /private/var/tmp/nmx-reloc.XXXXXX); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/a/gpu-userland"; cp -R "$U"/. "$T/a/gpu-userland/"; cp -R "$O" "$T/a/gpu-userland/opencl"
cat > "$T/probe.c" <<'E'
#include <dlfcn.h>
#include <stdio.h>
int probe(void) {   /* runs inside the bundle: the dlopen is resolved against this image's rpaths */
    void *h = dlopen("@rpath/libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
    printf("%s zink-style @rpath/libvulkan.1.dylib from the OpenCL bundle%s%s\n", h ? "ok  " : "FAIL", h ? "" : ": ", h ? "" : dlerror());
    return h != 0;
}
E
cat > "$T/main.c" <<'E'
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
static int fails;
static void *open_(const char *p) { void *h = dlopen(p, RTLD_NOW | RTLD_LOCAL); if (!h) { printf("FAIL open %s: %s\n", p, dlerror()); fails++; } else printf("ok   open %s\n", p); return h; }
static void sym(void *h, const char *n, const char *w) { if (h && !dlsym(h, n)) { printf("FAIL %s lacks %s\n", w, n); fails++; } else if (h) printf("ok   %s exports %s\n", w, n); }
int main(int argc, char **argv) {
    char p[1024]; const char *root = argv[1];
    snprintf(p, sizeof p, "%s/libvulkan_radeon.dylib", root); sym(open_(p), "vk_icdGetInstanceProcAddr", "RADV");
    snprintf(p, sizeof p, "%s/libvulkan_intel.dylib", root); sym(open_(p), "vk_icdGetInstanceProcAddr", "ANV");
    snprintf(p, sizeof p, "%s/libvulkan.1.dylib", root); void *l = open_(p); sym(l, "vkGetInstanceProcAddr", "loader"); sym(l, "vkGetDeviceProcAddr", "loader");
    snprintf(p, sizeof p, "%s/opencl/lib/libprobe.dylib", root); void *pr = open_(p);
    if (pr) { int (*f)(void) = (int (*)(void))dlsym(pr, "probe"); if (!f || !f()) fails++; }
    return fails != 0;
}
E
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -o "$T/main" "$T/main.c"
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -dynamiclib -o "$T/a/gpu-userland/opencl/lib/libprobe.dylib" "$T/probe.c" \
  -Wl,-rpath,@loader_path -Wl,-rpath,@loader_path/../..
env -i HOME="$HOME" arch -x86_64 "$T/main" "$T/a/gpu-userland"
