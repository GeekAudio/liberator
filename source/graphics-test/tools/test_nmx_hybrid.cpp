/* The scan-out answer an AMD or Intel panel gives the NVIDIA display pipe (xkpi/xnu/nmx_hybrid.h), on the host.
 *   c++ -std=c++17 -Wall -I../xkpi/xnu test_nmx_hybrid.cpp -o /tmp/t && /tmp/t     -> 0 failed */
#include <stdio.h>
#include <string.h>
#include "nmx_hybrid.h"

static int fails;
#define ARM(name, cond) do { if (cond) printf("ok   %s\n", name); else { printf("FAIL %s\n", name); fails++; } } while (0)

int main()
{
    ARM("no boot-arg: off", nmx_hybrid_level(0, 1) == 0);
    ARM("nmhybrid=1 to 4 turn the copy path on", nmx_hybrid_level(1, 1) == 1 && nmx_hybrid_level(1, 2) == 1 && nmx_hybrid_level(1, 3) == 1 && nmx_hybrid_level(1, 4) == 1);
    ARM("nmhybrid=0, 5 and -1 are off", nmx_hybrid_level(1, 0) == 0 && nmx_hybrid_level(1, 5) == 0 && nmx_hybrid_level(1, -1) == 0);
    static uint32_t buf[16];
    NMXVramRequest r; memset(&r, 0, sizeof r); r.version = NMX_HYBRID_VRAM_ABI;
    ARM("switch off: the framebuffer answers nothing, as before", nmx_hybrid_scanout_reply(0, &r, (uint64_t)(uintptr_t)buf, 1920, 1080, 7680) == NMX_HYBRID_OFF && r.kva == nullptr);
    ARM("switch on: CPU mapping and geometry are returned",
        nmx_hybrid_scanout_reply(1, &r, (uint64_t)(uintptr_t)buf, 1920, 1080, 7680) == NMX_HYBRID_OK && r.kva == buf && r.width == 1920 && r.height == 1080 && r.pitch == 7680);
    ARM("switch on: phys is 0, which is how NVAccel knows to copy rather than treat it as VRAM", r.phys == 0 && r.actualSize == 0);
    r.version = 1;
    ARM("another ABI version is refused", nmx_hybrid_scanout_reply(1, &r, (uint64_t)(uintptr_t)buf, 1920, 1080, 7680) == NMX_HYBRID_BAD_VERSION);
    r.version = NMX_HYBRID_VRAM_ABI;
    ARM("a buffer that is not mapped yet is not ready", nmx_hybrid_scanout_reply(1, &r, 0, 1920, 1080, 7680) == NMX_HYBRID_NOT_READY);
    ARM("a pitch under 4 bytes a pixel is not ready", nmx_hybrid_scanout_reply(1, &r, (uint64_t)(uintptr_t)buf, 1920, 1080, 4000) == NMX_HYBRID_NOT_READY);
    ARM("a NULL request is refused", nmx_hybrid_scanout_reply(1, nullptr, (uint64_t)(uintptr_t)buf, 1920, 1080, 7680) == NMX_HYBRID_BAD_VERSION);
    printf("%d failed\n", fails);
    return fails != 0;
}
