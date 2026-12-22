/*
 * Vulkan video decode of AV1 and VP9 on RADV and ANV (VK_KHR_video_decode_av1, VK_KHR_video_decode_vp9): a synchronous
 * decoder. Samples (AV1 temporal units, VP9 frames or superframes) go in; shown frames come out as two-plane 4:2:0 data in host
 * memory, ready for nmx_vidconv.h and a CoreVideo buffer. H.264 and HEVC are not decoded here (see docs/STATUS.md).
 *
 * Every Vulkan entry point is called through the table below, which the owner fills from vkGetDeviceProcAddr (or, in
 * tools/test_vkdec_submit.py, with recording stand-ins), so the whole submission can be checked without a GPU.
 */
#ifndef NMX_VKDEC_H
#define NMX_VKDEC_H

#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#define NMX_VKDEC_AV1 1
#define NMX_VKDEC_VP9 2
#define NMX_VKDEC_H264 3
#define NMX_VKDEC_H265 4   /* H.265 Main and Main 10 */

enum {
    NMX_VKDEC_OK = 0,
    NMX_VKDEC_ENOMEM = -1,
    NMX_VKDEC_EUNSUPPORTED = -2,    /* the device cannot decode this profile, size or format */
    NMX_VKDEC_EBITSTREAM = -3,      /* the sample is not a valid stream, or refers to a reference that is not there */
    NMX_VKDEC_EVULKAN = -4,         /* a Vulkan call failed */
    NMX_VKDEC_EARG = -5
};

#define NMX_VKFN(name) PFN_vk##name name
struct nmx_vkfns {
    NMX_VKFN(GetPhysicalDeviceVideoCapabilitiesKHR);
    NMX_VKFN(GetPhysicalDeviceVideoFormatPropertiesKHR);
    NMX_VKFN(GetPhysicalDeviceMemoryProperties);
    NMX_VKFN(CreateVideoSessionKHR);
    NMX_VKFN(DestroyVideoSessionKHR);
    NMX_VKFN(GetVideoSessionMemoryRequirementsKHR);
    NMX_VKFN(BindVideoSessionMemoryKHR);
    NMX_VKFN(CreateVideoSessionParametersKHR);
    NMX_VKFN(DestroyVideoSessionParametersKHR);
    NMX_VKFN(CreateImage);
    NMX_VKFN(DestroyImage);
    NMX_VKFN(GetImageMemoryRequirements);
    NMX_VKFN(BindImageMemory);
    NMX_VKFN(CreateImageView);
    NMX_VKFN(DestroyImageView);
    NMX_VKFN(CreateBuffer);
    NMX_VKFN(DestroyBuffer);
    NMX_VKFN(GetBufferMemoryRequirements);
    NMX_VKFN(BindBufferMemory);
    NMX_VKFN(AllocateMemory);
    NMX_VKFN(FreeMemory);
    NMX_VKFN(MapMemory);
    NMX_VKFN(UnmapMemory);
    NMX_VKFN(CreateCommandPool);
    NMX_VKFN(DestroyCommandPool);
    NMX_VKFN(AllocateCommandBuffers);
    NMX_VKFN(ResetCommandBuffer);
    NMX_VKFN(BeginCommandBuffer);
    NMX_VKFN(EndCommandBuffer);
    NMX_VKFN(CmdBeginVideoCodingKHR);
    NMX_VKFN(CmdEndVideoCodingKHR);
    NMX_VKFN(CmdControlVideoCodingKHR);
    NMX_VKFN(CmdDecodeVideoKHR);
    NMX_VKFN(CmdPipelineBarrier2);
    NMX_VKFN(CmdCopyImageToBuffer);
    NMX_VKFN(CreateFence);
    NMX_VKFN(DestroyFence);
    NMX_VKFN(ResetFences);
    NMX_VKFN(WaitForFences);
    NMX_VKFN(QueueSubmit);
    NMX_VKFN(CreateSemaphore);
    NMX_VKFN(DestroySemaphore);
};
#undef NMX_VKFN

/* Fills the table from a vkGetDeviceProcAddr-style resolver; returns the number of entries it could not resolve. */
int nmx_vkfns_load(struct nmx_vkfns *t, PFN_vkVoidFunction (*resolve)(void *ctx, const char *name), void *ctx);

struct nmx_vkdev {
    VkPhysicalDevice phys;
    VkDevice dev;
    VkQueue decode_queue;
    uint32_t decode_family;
    VkQueue copy_queue;             /* a queue that can copy images to buffers (graphics, compute or transfer) */
    uint32_t copy_family;
};

/* A shown frame in host memory. Valid until the next call on the decoder. */
struct nmx_vkdec_frame {
    uint32_t width, height, bit_depth;
    const uint8_t *y, *c;           /* luma plane and interleaved chroma plane */
    uint32_t y_pitch, c_pitch;
};

struct nmx_vkdec;

/* Opens a decoder for a codec (NMX_VKDEC_AV1 or _VP9) at a coded size and bit depth (8 or 10). Fails with
   NMX_VKDEC_EUNSUPPORTED when the device lacks the codec, the profile (4:2:0 only), the size or the picture format. */
int nmx_vkdec_open(struct nmx_vkdec **out, const struct nmx_vkfns *fn, const struct nmx_vkdev *dev, int codec,
                   uint32_t max_width, uint32_t max_height, uint32_t bit_depth);

/* Decodes one sample. Every shown frame it contains is passed to emit(ctx, frame) in order; a frame that is not shown only
   updates the references. Returns 0 or a NMX_VKDEC error; after an error the references are as before the failing frame. */
int nmx_vkdec_decode(struct nmx_vkdec *d, const uint8_t *data, size_t len,
                     int (*emit)(void *ctx, const struct nmx_vkdec_frame *f), void *ctx);

/* H.264 only: how the NAL units of a sample are delimited. 1 to 4: each is preceded by its length in that many bytes (MP4: the lengthSizeMinusOne
   of the avcC box plus one); 0 (the default): Annex B start codes. */
void nmx_vkdec_set_nal_length(struct nmx_vkdec *d, unsigned bytes);

void nmx_vkdec_close(struct nmx_vkdec *d);

/* How a sample was split and what happened, for the owner's log and the tests */
struct nmx_vkdec_stats {
    uint32_t frames_decoded, frames_shown, submits;
};
void nmx_vkdec_stats(const struct nmx_vkdec *d, struct nmx_vkdec_stats *s);

#endif
