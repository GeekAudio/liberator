/*
 * The Vulkan device the video decoder runs on: loads the Vulkan loader of the AMD/Intel userland, creates an instance and a
 * device with the video decode extensions on the first GPU that has a decode queue, and hands nmx_vkdec.c its dispatch table.
 * Which GPU is the first follows MESA_VK_DEVICE_SELECT / DRI_PRIME, as for the Metal plugin.
 */
#ifndef NMX_VKCTX_H
#define NMX_VKCTX_H

#include <stdint.h>
#include <vulkan/vulkan.h>
#include "nmx_vkdec.h"

/* Picks the queue family that decodes video and one that can copy images to buffers. Pure over the properties, so the host test
   covers it. Returns 0 on success, -1 when there is no decode family or no copy-capable family. */
static inline int nmx_vk_pick_queues(const VkQueueFamilyProperties *p, uint32_t n, uint32_t *decode, uint32_t *copy)
{
    uint32_t i;
    int have_d = 0, have_c = 0;

    for (i = 0; i < n; i++) {
        if (p[i].queueCount && (p[i].queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR)) { *decode = i; have_d = 1; break; }
    }
    if (!have_d)
        return -1;
    /* the decode family itself when it can copy (nothing to hand over between families), else the first family that can */
    if (p[*decode].queueFlags & (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
        *copy = *decode;
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (p[i].queueCount && (p[i].queueFlags & (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT))) { *copy = i; have_c = 1; break; }
    }
    return have_c ? 0 : -1;
}

struct nmx_vkctx;

/* loader_path: the Vulkan loader library (NULL: libvulkan.1.dylib on the dynamic loader's path). */
int nmx_vkctx_open(struct nmx_vkctx **out, const char *loader_path);
void nmx_vkctx_close(struct nmx_vkctx *c);
const struct nmx_vkfns *nmx_vkctx_fns(const struct nmx_vkctx *c);
const struct nmx_vkdev *nmx_vkctx_dev(const struct nmx_vkctx *c);
/* which codecs the device decodes: bit 0 AV1, bit 1 VP9, bit 2 H.264, bit 3 H.265 (device extensions present) */
unsigned nmx_vkctx_codecs(const struct nmx_vkctx *c);

#endif
