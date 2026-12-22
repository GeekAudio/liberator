/*
 * Hybrid laptops, display side for AMD and Intel GPUs driven by NMXGPU.
 *
 * On a laptop whose panel is wired to the AMD or Intel GPU, the NVIDIA GPU composites the desktop (NVAccel) and its
 * display pipe copies each frame into this GPU's scan-out buffer. NVAccel finds that buffer by asking the framebuffer
 * for "nvScanoutInfo"; a buffer with a CPU mapping and no VRAM address (phys 0) is what tells it the panel belongs to
 * another GPU and frames must be copied. This header holds that answer and the switch, in plain C++ with no kernel
 * headers so tools/test_nmx_hybrid.cpp runs it on the host.
 *
 * Switch: boot-arg nmhybrid=1 (copy). Absent, 0 or any other value: off, and nothing in nmx_fb.cpp changes behaviour.
 * The same boot-arg drives NVAccel and NMIntelFB; levels 2 to 4 (zero-copy import, panel-owned buffers, copy engine) are Intel-only and treated as 1 here.
 *
 * The request layout is the NVIDIA driver's NVRMVramRequest, ABI version 2 (nvrm_vram_abi.h); the size
 * assertion below fails the build when it drifts.
 */
#pragma once
#include <stdint.h>

#define NMX_HYBRID_FN_SCANOUT  "nvScanoutInfo"
#define NMX_HYBRID_VRAM_ABI    2u
#define NMX_HYBRID_DEPENDENT_ID    0x4E56524D00000001ull   /* the NVIDIA driver's controller id: groups this panel with its heads */
#define NMX_HYBRID_DEPENDENT_INDEX 4u                      /* head 4: heads 0-3 are the NVIDIA card's own outputs */

struct NMXVramRequest {
    unsigned int       version;
    unsigned int       flags;
    unsigned long long size;
    unsigned long long actualSize;
    unsigned long long phys;
    void              *kva;
    void              *handle;
    unsigned long long mappedTotal;
    unsigned int width, height, pitch;
    unsigned long long allocationCookie;
};
static_assert(sizeof(NMXVramRequest) == 80, "NMXVramRequest no longer matches NVRMVramRequest (NVRM_VRAM_ABI_VERSION 2)");

/* 'present' is the boot-arg parse result */
static inline int nmx_hybrid_level(int present, long long value)
{
    return (present && value >= 1 && value <= 4) ? 1 : 0;
}

/* With independent outputs (nmxfb_outputs=1) there is one framebuffer per output; only the primary panel (slot 0, or -1
   for the one shared buffer) belongs to the NVIDIA GPU's head 4. A second monitor on this GPU is an ordinary output. */
static inline int nmx_hybrid_level_for_slot(int level, int slot)
{
    return slot <= 0 ? level : 0;
}

enum { NMX_HYBRID_OK = 0, NMX_HYBRID_BAD_VERSION = -1, NMX_HYBRID_NOT_READY = -2, NMX_HYBRID_OFF = -3 };

/* The answer to nvScanoutInfo: the buffer's CPU mapping and geometry, and phys 0 so NVAccel copies into it. */
static inline int nmx_hybrid_scanout_reply(int level, NMXVramRequest *r, uint64_t kva, uint32_t width, uint32_t height,
                                           uint32_t pitch)
{
    if (!level) return NMX_HYBRID_OFF;
    if (!r || r->version != NMX_HYBRID_VRAM_ABI) return NMX_HYBRID_BAD_VERSION;
    if (!kva || !width || !height || pitch < 4u * width) return NMX_HYBRID_NOT_READY;
    r->kva = (void *)(uintptr_t)kva;
    r->phys = 0;
    r->actualSize = 0;
    r->width = width; r->height = height; r->pitch = pitch;
    return NMX_HYBRID_OK;
}
