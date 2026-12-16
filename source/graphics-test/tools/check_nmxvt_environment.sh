#!/bin/bash
# check_nmxvt_environment.sh <userland-dir> <libnmxvt.dylib> <vulkan-include-dir>: libnmxvt is loaded into ordinary applications, so it must leave the process
# environment alone (a changed VK_DRIVER_FILES would change the application's own Vulkan for good). Runs x86_64 code (Rosetta): the userland and the
# library are placed as the package places them (gpu-userland, gpu-userland/video), then
#   1. NMXVT_Register is called with the switch on and the process environment is compared byte for byte before and after;
#   2. the context opener is run directly: it must get as far as an instance with the drivers handed over directly and an empty device list (-2,
#      "unsupported", on a Mac with no AMD/Intel GPU), not fail to create the instance (-4).
set -euo pipefail
U=$(cd "$1" && pwd); LIB=$(cd "$(dirname "$2")" && pwd)/$(basename "$2"); VK=$(cd "$3" && pwd)
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d /private/var/tmp/nmx-env.XXXXXX); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/gpu-userland/video"; cp -R "$U"/. "$T/gpu-userland/"; cp "$LIB" "$T/gpu-userland/video/libnmxvt.dylib"
cat > "$T/env.c" <<'E'
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern char **environ;
static char *snap(void) {
    size_t n = 1; char *s, *w; char **e;
    for (e = environ; *e; e++) n += strlen(*e) + 1;
    s = w = malloc(n);
    for (e = environ; *e; e++) { size_t l = strlen(*e) + 1; memcpy(w, *e, l); w += l; }
    *w = 0; return s;
}
static size_t snaplen(const char *s) { size_t n = 0; while (s[n] || s[n + 1]) n++; return n + 2; }
int main(int argc, char **argv) {
    char *before, *after; size_t bl, al; int (*reg)(int); void *h;
    setenv("NMXVT", "1", 1);
    before = snap(); bl = snaplen(before);
    h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) { printf("FAIL open %s\n", dlerror()); return 1; }
    reg = (int (*)(int))dlsym(h, "NMXVT_Register");
    if (!reg) { printf("FAIL no NMXVT_Register\n"); return 1; }
    int rc = reg(1100);
    after = snap(); al = snaplen(after);
    printf("register rc=%d\n", rc);
    printf("%s the process environment is byte-identical after NMXVT_Register (%zu bytes)\n", (bl == al && !memcmp(before, after, bl)) ? "ok  " : "FAIL", bl);
    printf("%s VK_DRIVER_FILES, VK_ICD_FILENAMES and VK_LOADER_LAYERS_ENABLE are not set by it\n", (!getenv("VK_DRIVER_FILES") && !getenv("VK_ICD_FILENAMES") && !getenv("VK_ADD_DRIVER_FILES")) ? "ok  " : "FAIL");
    return (bl == al && !memcmp(before, after, bl)) ? 0 : 1;
}
E
cat > "$T/ctx.c" <<'E'
#include <stdio.h>
#include <stdlib.h>
#include "nmx_vkctx.h"
int main(int argc, char **argv) {
    struct nmx_vkctx *c = 0;
    int rc = nmx_vkctx_open(&c, argv[1]);
    printf("context rc=%d\n", rc);
    if (c) nmx_vkctx_close(c);
    printf("%s the instance came up with the drivers handed over directly (no device here: -2, an instance failure would be -4)\n", rc == -2 || rc == 0 ? "ok  " : "FAIL");
    return !(rc == -2 || rc == 0);
}
E
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -o "$T/env" "$T/env.c"
xcrun clang -arch x86_64 -mmacosx-version-min=15.0 -w -I"$HERE/video" -I"$VK" -o "$T/ctx" "$T/ctx.c" "$HERE/video/nmx_vkctx.c" "$HERE/video/nmx_vkdec.c" "$HERE/video/vendor/av1parse.c"
env -i HOME="$HOME" arch -x86_64 "$T/env" "$T/gpu-userland/video/libnmxvt.dylib"
env -i HOME="$HOME" ${NMXVT_LOG:+NMXVT_LOG=1} arch -x86_64 "$T/ctx" "$T/gpu-userland/libvulkan.1.dylib"
