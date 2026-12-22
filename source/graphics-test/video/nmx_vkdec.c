/*
 * Vulkan video decode of AV1 and VP9: see nmx_vkdec.h. One frame is in flight: the decode is submitted to the decode queue,
 * and a shown frame is then copied to host memory by a queue that can copy images, ordered after the decode by a semaphore.
 * Reference pictures stay in device images (a pool of nine: eight reference slots and the picture being decoded).
 */
#include <stdlib.h>
#include <string.h>
#include "nmx_vkdec.h"
#include "nmx_vkmap.h"
#include "nmx_vkh264.h"
#include "nmx_vkh265.h"
#include "nmx_filmgrain.h"

#define POOL 17                 /* H.264 and HEVC keep sixteen reference frames and decode one more; AV1 and VP9 use the first nine */
#define VKR(x) do { if ((x) != VK_SUCCESS) { rc = NMX_VKDEC_EVULKAN; goto fail; } } while (0)

/* an H.264 picture being collected: its slices as an Annex B byte stream, with each slice's offset */
struct nmx_h264_pic {
    int have, intra;
    struct nmx_h264_slice first, last;
    uint32_t nslice, offs[1024];
    uint8_t *buf;
    size_t len, cap;
};

/* an H.265 picture being collected: its slice segments as an Annex B byte stream, with each segment's offset */
struct nmx_hevc_coll {
    int have;
    struct nmx_hevc_slice first;
    uint32_t nslice, offs[1024];
    uint8_t *buf;
    size_t len, cap;
};

struct nmx_vkdec {
    struct nmx_vkfns fn;
    struct nmx_vkdev dv;
    int codec;
    uint32_t max_w, max_h, depth;
    uint32_t max_active;                        /* reference pictures one decode may use (the session's maxActiveReferencePictures) */
    int slots;                                  /* picture buffers this codec needs: 9 for AV1 and VP9, 17 for H.264 */
    unsigned nal_len;                           /* H.264: bytes of each NAL unit's length prefix, 0 = Annex B start codes */
    VkVideoDecodeH264ProfileInfoKHR h264_profile;
    VkVideoDecodeH265ProfileInfoKHR h265_profile;
    VkFormat format;
    int coincide;                               /* the decoder can write a picture to the image it keeps as a reference */
    VkDeviceSize buf_off_align, buf_size_align;
    VkVideoProfileInfoKHR profile;
    VkVideoDecodeAV1ProfileInfoKHR av1_profile;
    VkVideoDecodeVP9ProfileInfoKHR vp9_profile;
    VkVideoProfileListInfoKHR profile_list;
    VkPhysicalDeviceMemoryProperties memprops;

    VkVideoSessionKHR session;
    VkVideoSessionParametersKHR params;
    VkDeviceMemory *session_mem;
    uint32_t session_mem_n;
    int started;                                /* the session has been reset (first use) */

    VkImage image[POOL];
    VkImageView view[POOL];
    VkDeviceMemory image_mem[POOL];
    VkImageLayout layout[POOL];
    VkImage out_image;                          /* the decode target when the decoder cannot write the reference image */
    VkImageView out_view;
    VkDeviceMemory out_mem;
    VkImageLayout out_layout;

    VkBuffer bits;
    VkDeviceMemory bits_mem;
    uint8_t *bits_ptr;
    VkDeviceSize bits_cap;
    VkBuffer rb;
    VkDeviceMemory rb_mem;
    uint8_t *rb_ptr;
    VkDeviceSize rb_cap;

    VkCommandPool pool_d, pool_c;
    VkCommandBuffer cmd_d, cmd_c;
    VkFence fence_d, fence_c;
    VkSemaphore sem;

    struct nmx_dpb dpb;
    uint32_t pool_w[POOL], pool_h[POOL];
    StdVideoDecodeAV1ReferenceInfo av1_ref[POOL];
    struct nmx_fg fg[POOL];                     /* film grain of each stored picture (apply = num_y/num_cb/num_cr/cfl set), AV1 */
    uint8_t fg_on[POOL];
    int grain;                                  /* add film grain on the host after the copy (NMXVT_GRAIN=0 leaves it out) */

    Av1State av1;
    struct nmx_h264_sps sps[NMX_H264_MAX_SPS];
    struct nmx_h264_pps pps[NMX_H264_MAX_PPS];
    struct nmx_h264_state h264;
    int h264_dirty;
    struct nmx_h264_pic hp;
    struct nmx_hevc_vps vps[NMX_HEVC_MAX_VPS];
    struct nmx_hevc_sps hsps[NMX_HEVC_MAX_SPS];
    struct nmx_hevc_pps hpps[NMX_HEVC_MAX_PPS];
    struct nmx_hevc_state hevc;
    int h265_dirty;
    struct nmx_hevc_coll hq;
    Av1Seq av1_seq_params;                      /* the sequence the session parameters were made from */
    int av1_have_params;
    struct nmx_vp9_ref vp9_refs[NMX_VP9_REFS];
    struct nmx_vkdec_stats stats;

    /* scratch, kept here so that several decoders in one process do not share it */
    struct nmx_vk_av1_seq vs;
    struct nmx_vk_av1_pic apic;
    struct nmx_vk_vp9_pic vpic;
    Av1Frame frame;
    Av1Tile tiles[AV1_MAX_TILES], tg[AV1_MAX_TILES];
    size_t tile_base[AV1_MAX_TILES];
};

int nmx_vkfns_load(struct nmx_vkfns *t, PFN_vkVoidFunction (*resolve)(void *ctx, const char *name), void *ctx)
{
    int missing = 0;
#define L(n) do { t->n = (PFN_vk##n)resolve(ctx, "vk" #n); if (!t->n) missing++; } while (0)
    L(GetPhysicalDeviceVideoCapabilitiesKHR); L(GetPhysicalDeviceVideoFormatPropertiesKHR); L(GetPhysicalDeviceMemoryProperties);
    L(CreateVideoSessionKHR); L(DestroyVideoSessionKHR); L(GetVideoSessionMemoryRequirementsKHR); L(BindVideoSessionMemoryKHR);
    L(CreateVideoSessionParametersKHR); L(DestroyVideoSessionParametersKHR);
    L(CreateImage); L(DestroyImage); L(GetImageMemoryRequirements); L(BindImageMemory); L(CreateImageView); L(DestroyImageView);
    L(CreateBuffer); L(DestroyBuffer); L(GetBufferMemoryRequirements); L(BindBufferMemory);
    L(AllocateMemory); L(FreeMemory); L(MapMemory); L(UnmapMemory);
    L(CreateCommandPool); L(DestroyCommandPool); L(AllocateCommandBuffers); L(ResetCommandBuffer); L(BeginCommandBuffer); L(EndCommandBuffer);
    L(CmdBeginVideoCodingKHR); L(CmdEndVideoCodingKHR); L(CmdControlVideoCodingKHR); L(CmdDecodeVideoKHR);
    L(CmdPipelineBarrier2); L(CmdCopyImageToBuffer);
    L(CreateFence); L(DestroyFence); L(ResetFences); L(WaitForFences); L(QueueSubmit);
    L(CreateSemaphore); L(DestroySemaphore);
#undef L
    return missing;
}

static int mem_type(const struct nmx_vkdec *d, uint32_t bits, VkMemoryPropertyFlags want)
{
    uint32_t i;

    for (i = 0; i < d->memprops.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (d->memprops.memoryTypes[i].propertyFlags & want) == want)
            return (int)i;
    return -1;
}

static int alloc_mem(struct nmx_vkdec *d, const VkMemoryRequirements *r, VkMemoryPropertyFlags want, VkDeviceMemory *m)
{
    int t = mem_type(d, r->memoryTypeBits, want);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };

    if (t < 0)
        return NMX_VKDEC_ENOMEM;
    ai.allocationSize = r->size;
    ai.memoryTypeIndex = (uint32_t)t;
    return d->fn.AllocateMemory(d->dv.dev, &ai, 0, m) == VK_SUCCESS ? 0 : NMX_VKDEC_ENOMEM;
}

static int make_image(struct nmx_vkdec *d, VkImageUsageFlags usage, VkImage *img, VkImageView *view, VkDeviceMemory *mem)
{
    uint32_t fams[2] = { d->dv.decode_family, d->dv.copy_family };
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    VkMemoryRequirements mr;
    int rc;

    ci.pNext = &d->profile_list;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = d->format;
    ci.extent.width = d->max_w; ci.extent.height = d->max_h; ci.extent.depth = 1;
    ci.mipLevels = 1; ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (d->dv.decode_family != d->dv.copy_family) {
        ci.sharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = 2;
        ci.pQueueFamilyIndices = fams;
    } else {
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    if (d->fn.CreateImage(d->dv.dev, &ci, 0, img) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    d->fn.GetImageMemoryRequirements(d->dv.dev, *img, &mr);
    rc = alloc_mem(d, &mr, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, mem);
    if (rc)
        return rc;
    if (d->fn.BindImageMemory(d->dv.dev, *img, *mem, 0) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    vi.image = *img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = d->format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
    if (d->fn.CreateImageView(d->dv.dev, &vi, 0, view) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    return 0;
}

static int make_buffer(struct nmx_vkdec *d, VkDeviceSize size, VkBufferUsageFlags usage, int profile, VkBuffer *b,
                       VkDeviceMemory *m, uint8_t **ptr)
{
    uint32_t fams[2] = { d->dv.decode_family, d->dv.copy_family };
    VkBufferCreateInfo ci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    VkMemoryRequirements mr;
    void *p = 0;
    int rc;

    if (profile)
        ci.pNext = &d->profile_list;
    ci.size = size;
    ci.usage = usage;
    if (d->dv.decode_family != d->dv.copy_family) {
        ci.sharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = 2;
        ci.pQueueFamilyIndices = fams;
    }
    if (d->fn.CreateBuffer(d->dv.dev, &ci, 0, b) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    d->fn.GetBufferMemoryRequirements(d->dv.dev, *b, &mr);
    rc = alloc_mem(d, &mr, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, m);
    if (rc)
        return rc;
    if (d->fn.BindBufferMemory(d->dv.dev, *b, *m, 0) != VK_SUCCESS ||
        d->fn.MapMemory(d->dv.dev, *m, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    *ptr = p;
    return 0;
}

static void free_buffer(struct nmx_vkdec *d, VkBuffer *b, VkDeviceMemory *m, uint8_t **ptr)
{
    if (*ptr) { d->fn.UnmapMemory(d->dv.dev, *m); *ptr = 0; }
    if (*b) { d->fn.DestroyBuffer(d->dv.dev, *b, 0); *b = VK_NULL_HANDLE; }
    if (*m) { d->fn.FreeMemory(d->dv.dev, *m, 0); *m = VK_NULL_HANDLE; }
}

static uint64_t align_up(uint64_t v, uint64_t a) { return a > 1 ? (v + a - 1) / a * a : v; }

void nmx_vkdec_close(struct nmx_vkdec *d)
{
    uint32_t i;

    if (!d)
        return;
    if (d->fence_d) d->fn.DestroyFence(d->dv.dev, d->fence_d, 0);
    if (d->fence_c) d->fn.DestroyFence(d->dv.dev, d->fence_c, 0);
    if (d->sem) d->fn.DestroySemaphore(d->dv.dev, d->sem, 0);
    if (d->pool_d) d->fn.DestroyCommandPool(d->dv.dev, d->pool_d, 0);
    if (d->pool_c) d->fn.DestroyCommandPool(d->dv.dev, d->pool_c, 0);
    free_buffer(d, &d->bits, &d->bits_mem, &d->bits_ptr);
    free_buffer(d, &d->rb, &d->rb_mem, &d->rb_ptr);
    for (i = 0; i < POOL; i++) {
        if (d->view[i]) d->fn.DestroyImageView(d->dv.dev, d->view[i], 0);
        if (d->image[i]) d->fn.DestroyImage(d->dv.dev, d->image[i], 0);
        if (d->image_mem[i]) d->fn.FreeMemory(d->dv.dev, d->image_mem[i], 0);
    }
    if (d->out_view) d->fn.DestroyImageView(d->dv.dev, d->out_view, 0);
    if (d->out_image) d->fn.DestroyImage(d->dv.dev, d->out_image, 0);
    if (d->out_mem) d->fn.FreeMemory(d->dv.dev, d->out_mem, 0);
    if (d->params) d->fn.DestroyVideoSessionParametersKHR(d->dv.dev, d->params, 0);
    if (d->session) d->fn.DestroyVideoSessionKHR(d->dv.dev, d->session, 0);
    for (i = 0; i < d->session_mem_n; i++)
        if (d->session_mem[i]) d->fn.FreeMemory(d->dv.dev, d->session_mem[i], 0);
    free(d->session_mem);
    free(d->hp.buf);
    free(d->hq.buf);
    free(d);
}

int nmx_vkdec_open(struct nmx_vkdec **out, const struct nmx_vkfns *fn, const struct nmx_vkdev *dev, int codec,
                   uint32_t max_w, uint32_t max_h, uint32_t depth)
{
    struct nmx_vkdec *d;
    VkVideoCapabilitiesKHR caps = { VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR };
    VkVideoDecodeCapabilitiesKHR dcaps = { VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR };
    VkVideoDecodeAV1CapabilitiesKHR acaps = { VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_CAPABILITIES_KHR };
    VkVideoDecodeVP9CapabilitiesKHR vcaps = { VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_CAPABILITIES_KHR };
    VkVideoDecodeH264CapabilitiesKHR hcaps = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_CAPABILITIES_KHR };
    VkVideoDecodeH265CapabilitiesKHR h5caps = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_CAPABILITIES_KHR };
    VkPhysicalDeviceVideoFormatInfoKHR fi = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_FORMAT_INFO_KHR };
    VkVideoFormatPropertiesKHR fp[16];
    uint32_t nfp = 16, i;
    VkVideoSessionCreateInfoKHR sci = { VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR };
    uint32_t nreq = 0;
    VkVideoSessionMemoryRequirementsKHR *req = 0;
    VkBindVideoSessionMemoryInfoKHR *bind = 0;
    VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkSemaphoreCreateInfo semi = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkImageUsageFlags usage;
    int rc = 0;

    *out = 0;
    if (!fn || !dev || (codec != NMX_VKDEC_AV1 && codec != NMX_VKDEC_VP9 && codec != NMX_VKDEC_H264 && codec != NMX_VKDEC_H265) || (depth != 8 && depth != 10) || !max_w || !max_h)
        return NMX_VKDEC_EARG;
    d = calloc(1, sizeof(*d));
    if (!d)
        return NMX_VKDEC_ENOMEM;
    d->fn = *fn;
    d->dv = *dev;
    d->codec = codec;
    d->slots = (codec == NMX_VKDEC_H264 || codec == NMX_VKDEC_H265) ? 17 : 9;
    nmx_hevc_state_reset(&d->hevc);
    d->max_w = max_w; d->max_h = max_h; d->depth = depth;
    d->fn.GetPhysicalDeviceMemoryProperties(dev->phys, &d->memprops);
    {
        const char *g = getenv("NMXVT_GRAIN");

        d->grain = !(g && g[0] == '0');
    }

    d->profile.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
    d->profile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
    d->profile.lumaBitDepth = d->profile.chromaBitDepth = depth == 8 ? VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR : VK_VIDEO_COMPONENT_BIT_DEPTH_10_BIT_KHR;
    if (codec == NMX_VKDEC_AV1) {
        d->av1_profile.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PROFILE_INFO_KHR;
        d->av1_profile.stdProfile = STD_VIDEO_AV1_PROFILE_MAIN;
        d->profile.pNext = &d->av1_profile;
        d->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR;
        dcaps.pNext = &acaps;
    } else if (codec == NMX_VKDEC_H264) {
        d->h264_profile.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PROFILE_INFO_KHR;
        d->h264_profile.stdProfileIdc = depth == 8 ? STD_VIDEO_H264_PROFILE_IDC_HIGH : STD_VIDEO_H264_PROFILE_IDC_HIGH_10;
        d->h264_profile.pictureLayout = VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_PROGRESSIVE_KHR;
        d->profile.pNext = &d->h264_profile;
        d->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR;
        dcaps.pNext = &hcaps;
    } else if (codec == NMX_VKDEC_H265) {
        d->h265_profile.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PROFILE_INFO_KHR;
        d->h265_profile.stdProfileIdc = depth == 8 ? STD_VIDEO_H265_PROFILE_IDC_MAIN : STD_VIDEO_H265_PROFILE_IDC_MAIN_10;
        d->profile.pNext = &d->h265_profile;
        d->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR;
        dcaps.pNext = &h5caps;
    } else {
        d->vp9_profile.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_PROFILE_INFO_KHR;
        d->vp9_profile.stdProfile = depth == 8 ? STD_VIDEO_VP9_PROFILE_0 : STD_VIDEO_VP9_PROFILE_2;
        d->profile.pNext = &d->vp9_profile;
        d->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_VP9_BIT_KHR;
        dcaps.pNext = &vcaps;
    }
    d->profile_list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
    d->profile_list.profileCount = 1;
    d->profile_list.pProfiles = &d->profile;

    caps.pNext = &dcaps;
    if (d->fn.GetPhysicalDeviceVideoCapabilitiesKHR(dev->phys, &d->profile, &caps) != VK_SUCCESS) {
        rc = NMX_VKDEC_EUNSUPPORTED;
        goto fail;
    }
    if (caps.maxCodedExtent.width < max_w || caps.maxCodedExtent.height < max_h || caps.maxDpbSlots < (uint32_t)d->slots ||
        caps.minCodedExtent.width > max_w || caps.minCodedExtent.height > max_h) {
        rc = NMX_VKDEC_EUNSUPPORTED;
        goto fail;
    }
    d->coincide = !!(dcaps.flags & VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR);
    d->buf_off_align = caps.minBitstreamBufferOffsetAlignment;
    d->buf_size_align = caps.minBitstreamBufferSizeAlignment;

    /* the picture format for the images that serve as reference and output */
    usage = VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (d->coincide)
        usage |= VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR;
    fi.pNext = &d->profile_list;
    fi.imageUsage = usage;
    for (i = 0; i < 16; i++) { memset(&fp[i], 0, sizeof fp[i]); fp[i].sType = VK_STRUCTURE_TYPE_VIDEO_FORMAT_PROPERTIES_KHR; }
    if (d->fn.GetPhysicalDeviceVideoFormatPropertiesKHR(dev->phys, &fi, &nfp, fp) != VK_SUCCESS || nfp == 0) {
        rc = NMX_VKDEC_EUNSUPPORTED;
        goto fail;
    }
    d->format = VK_FORMAT_UNDEFINED;
    for (i = 0; i < nfp; i++) {
        VkFormat want = depth == 8 ? VK_FORMAT_G8_B8R8_2PLANE_420_UNORM : VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16;

        if (fp[i].format == want) { d->format = want; break; }
    }
    if (d->format == VK_FORMAT_UNDEFINED) {
        rc = NMX_VKDEC_EUNSUPPORTED;
        goto fail;
    }

    sci.queueFamilyIndex = dev->decode_family;
    sci.pVideoProfile = &d->profile;
    sci.pictureFormat = d->format;
    sci.maxCodedExtent.width = max_w; sci.maxCodedExtent.height = max_h;
    sci.referencePictureFormat = d->format;
    sci.maxDpbSlots = (uint32_t)d->slots;
    sci.maxActiveReferencePictures = codec == NMX_VKDEC_AV1 ? 7 : (codec == NMX_VKDEC_H264 || codec == NMX_VKDEC_H265) ? 16 : 3;
    if (sci.maxActiveReferencePictures > caps.maxActiveReferencePictures)
        sci.maxActiveReferencePictures = caps.maxActiveReferencePictures;
    d->max_active = sci.maxActiveReferencePictures;
    sci.pStdHeaderVersion = &caps.stdHeaderVersion;
    if (d->fn.CreateVideoSessionKHR(dev->dev, &sci, 0, &d->session) != VK_SUCCESS) {
        rc = NMX_VKDEC_EVULKAN;
        goto fail;
    }
    d->fn.GetVideoSessionMemoryRequirementsKHR(dev->dev, d->session, &nreq, 0);
    req = calloc(nreq ? nreq : 1, sizeof(*req));
    bind = calloc(nreq ? nreq : 1, sizeof(*bind));
    d->session_mem = calloc(nreq ? nreq : 1, sizeof(*d->session_mem));
    if (!req || !bind || !d->session_mem) {
        rc = NMX_VKDEC_ENOMEM;
        goto fail;
    }
    for (i = 0; i < nreq; i++)
        req[i].sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR;
    d->fn.GetVideoSessionMemoryRequirementsKHR(dev->dev, d->session, &nreq, req);
    for (i = 0; i < nreq; i++) {
        rc = alloc_mem(d, &req[i].memoryRequirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &d->session_mem[i]);
        if (rc)
            goto fail;
        d->session_mem_n = i + 1;
        bind[i].sType = VK_STRUCTURE_TYPE_BIND_VIDEO_SESSION_MEMORY_INFO_KHR;
        bind[i].memoryBindIndex = req[i].memoryBindIndex;
        bind[i].memory = d->session_mem[i];
        bind[i].memorySize = req[i].memoryRequirements.size;
    }
    VKR(d->fn.BindVideoSessionMemoryKHR(dev->dev, d->session, nreq, bind));

    for (i = 0; i < (uint32_t)d->slots; i++) {
        rc = make_image(d, usage, &d->image[i], &d->view[i], &d->image_mem[i]);
        if (rc)
            goto fail;
        d->layout[i] = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    if (!d->coincide) {
        rc = make_image(d, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &d->out_image, &d->out_view, &d->out_mem);
        if (rc)
            goto fail;
        d->out_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = dev->decode_family;
    VKR(d->fn.CreateCommandPool(dev->dev, &pci, 0, &d->pool_d));
    pci.queueFamilyIndex = dev->copy_family;
    VKR(d->fn.CreateCommandPool(dev->dev, &pci, 0, &d->pool_c));
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    cai.commandPool = d->pool_d;
    VKR(d->fn.AllocateCommandBuffers(dev->dev, &cai, &d->cmd_d));
    cai.commandPool = d->pool_c;
    VKR(d->fn.AllocateCommandBuffers(dev->dev, &cai, &d->cmd_c));
    VKR(d->fn.CreateFence(dev->dev, &fci, 0, &d->fence_d));
    VKR(d->fn.CreateFence(dev->dev, &fci, 0, &d->fence_c));
    VKR(d->fn.CreateSemaphore(dev->dev, &semi, 0, &d->sem));

    nmx_dpb_reset(&d->dpb);
    free(req); free(bind);
    *out = d;
    return 0;
fail:
    free(req); free(bind);
    nmx_vkdec_close(d);
    return rc ? rc : NMX_VKDEC_EVULKAN;
}

void nmx_vkdec_stats(const struct nmx_vkdec *d, struct nmx_vkdec_stats *s) { *s = d->stats; }

static void barrier(const struct nmx_vkdec *d, VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier2 b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    VkDependencyInfo di = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };

    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1; b.subresourceRange.layerCount = 1;
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    d->fn.CmdPipelineBarrier2(cb, &di);
}

static int ensure_bits(struct nmx_vkdec *d, VkDeviceSize need)
{
    if (need <= d->bits_cap)
        return 0;
    free_buffer(d, &d->bits, &d->bits_mem, &d->bits_ptr);
    need = (VkDeviceSize)align_up(need * 2, 4096);
    d->bits_cap = need;
    return make_buffer(d, need, VK_BUFFER_USAGE_VIDEO_DECODE_SRC_BIT_KHR, 1, &d->bits, &d->bits_mem, &d->bits_ptr);
}

/* Everything one decode needs besides the codec's picture info */
struct nmx_job {
    const void *pic_next;                       /* VkVideoDecodeAV1PictureInfoKHR or VkVideoDecodeVP9PictureInfoKHR */
    const uint8_t *bits;
    size_t bits_len;
    int cur;                                    /* pool image the picture is reconstructed into */
    const int *refs;                            /* pool indices of the distinct reference pictures */
    int nrefs;
    int av1;                                    /* attach VkVideoDecodeAV1DpbSlotInfoKHR to the slots */
    const StdVideoDecodeH264ReferenceInfo *h264_ref;   /* H.264: the reference info of each reference slot, and of the picture being set up */
    const StdVideoDecodeH264ReferenceInfo *h264_setup;
    const StdVideoDecodeH265ReferenceInfo *h265_ref;   /* H.265: the same */
    const StdVideoDecodeH265ReferenceInfo *h265_setup;
    uint32_t w, h;
};

static int run_decode(struct nmx_vkdec *d, const struct nmx_job *j)
{
    VkVideoPictureResourceInfoKHR res[POOL + 1];
    VkVideoReferenceSlotInfoKHR slots[POOL + 1], bind[POOL + 1];
    VkVideoDecodeAV1DpbSlotInfoKHR adpb[POOL + 1];
    VkVideoDecodeH264DpbSlotInfoKHR hdpb[POOL + 1];
    VkVideoDecodeH265DpbSlotInfoKHR h5dpb[POOL + 1];
    VkVideoPictureResourceInfoKHR dst = { VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR };
    VkVideoBeginCodingInfoKHR bi = { VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR };
    VkVideoEndCodingInfoKHR ei = { VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR };
    VkVideoCodingControlInfoKHR ci = { VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR };
    VkVideoDecodeInfoKHR di = { VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR };
    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    VkDeviceSize range;
    int i, n = 0, rc = 0;
    VkImage dst_img;

    range = (VkDeviceSize)align_up(j->bits_len, d->buf_size_align ? d->buf_size_align : 1);
    rc = ensure_bits(d, range);
    if (rc)
        return rc;
    memcpy(d->bits_ptr, j->bits, j->bits_len);
    if (range > j->bits_len)
        memset(d->bits_ptr + j->bits_len, 0, (size_t)(range - j->bits_len));

    memset(res, 0, sizeof res); memset(slots, 0, sizeof slots); memset(bind, 0, sizeof bind); memset(adpb, 0, sizeof adpb); memset(hdpb, 0, sizeof hdpb); memset(h5dpb, 0, sizeof h5dpb);
    /* the reference slots, by pool index */
    for (i = 0; i < j->nrefs; i++) {
        int p = j->refs[i];

        res[n].sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
        res[n].codedExtent.width = d->pool_w[p]; res[n].codedExtent.height = d->pool_h[p];
        res[n].imageViewBinding = d->view[p];
        slots[n].sType = bind[n].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
        slots[n].slotIndex = bind[n].slotIndex = p;
        slots[n].pPictureResource = bind[n].pPictureResource = &res[n];
        if (j->av1) {
            adpb[n].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_DPB_SLOT_INFO_KHR;
            adpb[n].pStdReferenceInfo = &d->av1_ref[p];
            slots[n].pNext = bind[n].pNext = &adpb[n];
        }
        if (j->h264_ref) {
            hdpb[n].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR;
            hdpb[n].pStdReferenceInfo = &j->h264_ref[i];
            slots[n].pNext = bind[n].pNext = &hdpb[n];
        }
        if (j->h265_ref) {
            h5dpb[n].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_DPB_SLOT_INFO_KHR;
            h5dpb[n].pStdReferenceInfo = &j->h265_ref[i];
            slots[n].pNext = bind[n].pNext = &h5dpb[n];
        }
        n++;
    }
    /* the picture being reconstructed: bound with slot -1 for the coding scope, set up as slot cur */
    res[n].sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
    res[n].codedExtent.width = j->w; res[n].codedExtent.height = j->h;
    res[n].imageViewBinding = d->view[j->cur];
    slots[n].sType = bind[n].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
    slots[n].slotIndex = j->cur;
    bind[n].slotIndex = -1;
    slots[n].pPictureResource = bind[n].pPictureResource = &res[n];
    if (j->av1) {
        adpb[n].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_DPB_SLOT_INFO_KHR;
        adpb[n].pStdReferenceInfo = &d->av1_ref[j->cur];
        slots[n].pNext = bind[n].pNext = &adpb[n];
    }
    if (j->h264_setup) {
        hdpb[n].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR;
        hdpb[n].pStdReferenceInfo = j->h264_setup;
        slots[n].pNext = bind[n].pNext = &hdpb[n];
    }
    if (j->h265_setup) {
        h5dpb[n].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_DPB_SLOT_INFO_KHR;
        h5dpb[n].pStdReferenceInfo = j->h265_setup;
        slots[n].pNext = bind[n].pNext = &h5dpb[n];
    }
    d->pool_w[j->cur] = j->w; d->pool_h[j->cur] = j->h;

    dst.codedExtent.width = j->w; dst.codedExtent.height = j->h;
    dst.imageViewBinding = d->coincide ? d->view[j->cur] : d->out_view;
    dst_img = d->coincide ? d->image[j->cur] : d->out_image;

    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    d->fn.ResetCommandBuffer(d->cmd_d, 0);
    if (d->fn.BeginCommandBuffer(d->cmd_d, &cbi) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    for (i = 0; i < j->nrefs; i++) {
        int p = j->refs[i];

        if (d->layout[p] != VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR) {
            barrier(d, d->cmd_d, d->image[p], d->layout[p], VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR);
            d->layout[p] = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
        }
    }
    barrier(d, d->cmd_d, d->image[j->cur], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR);
    d->layout[j->cur] = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
    if (!d->coincide) {
        barrier(d, d->cmd_d, d->out_image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR);
        d->out_layout = VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR;
    }
    bi.videoSession = d->session;
    bi.videoSessionParameters = d->params;
    bi.referenceSlotCount = (uint32_t)(j->nrefs + 1);
    bi.pReferenceSlots = bind;
    d->fn.CmdBeginVideoCodingKHR(d->cmd_d, &bi);
    if (!d->started) {
        ci.flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR;
        d->fn.CmdControlVideoCodingKHR(d->cmd_d, &ci);
        d->started = 1;
    }
    di.pNext = j->pic_next;
    di.srcBuffer = d->bits;
    di.srcBufferOffset = 0;
    di.srcBufferRange = range;
    di.dstPictureResource = dst;
    di.pSetupReferenceSlot = &slots[n];
    di.referenceSlotCount = (uint32_t)j->nrefs;
    di.pReferenceSlots = slots;
    d->fn.CmdDecodeVideoKHR(d->cmd_d, &di);
    d->fn.CmdEndVideoCodingKHR(d->cmd_d, &ei);
    /* the decoded picture is read back through GENERAL; the next decode that references it moves it to the DPB layout again */
    barrier(d, d->cmd_d, dst_img, d->coincide ? VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR : VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR,
            VK_IMAGE_LAYOUT_GENERAL);
    if (d->coincide)
        d->layout[j->cur] = VK_IMAGE_LAYOUT_GENERAL;
    else
        d->out_layout = VK_IMAGE_LAYOUT_GENERAL;
    if (d->fn.EndCommandBuffer(d->cmd_d) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;

    si.commandBufferCount = 1;
    si.pCommandBuffers = &d->cmd_d;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &d->sem;
    d->fn.ResetFences(d->dv.dev, 1, &d->fence_d);
    if (d->fn.QueueSubmit(d->dv.decode_queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    d->stats.submits++;
    return 0;
}

/* Copies the picture the last decode wrote (or a stored reference) to host memory and hands it to emit. wait_sem: the decode
   just submitted signals the semaphore; otherwise the image is already complete. */
static int read_back(struct nmx_vkdec *d, VkImage img, VkImageLayout *layout, uint32_t w, uint32_t h, uint32_t x0, uint32_t y0, int wait_sem, const struct nmx_fg *fg,
                     int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    uint32_t bps = d->depth > 8 ? 2 : 1, cw = (w + 1) / 2, ch = (h + 1) / 2;
    VkDeviceSize ysize = (VkDeviceSize)w * h * bps, csize = (VkDeviceSize)cw * 2 * bps * ch;
    VkDeviceSize coff = (VkDeviceSize)align_up(ysize, 64), total = coff + csize;
    VkBufferImageCopy cp[2];
    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    struct nmx_vkdec_frame fr;
    int rc = 0;

    if (total > d->rb_cap) {
        free_buffer(d, &d->rb, &d->rb_mem, &d->rb_ptr);
        d->rb_cap = (VkDeviceSize)align_up(total, 4096);
        rc = make_buffer(d, d->rb_cap, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 0, &d->rb, &d->rb_mem, &d->rb_ptr);
        if (rc)
            return rc;
    }
    memset(cp, 0, sizeof cp);
    cp[0].bufferOffset = 0;
    cp[0].imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_0_BIT;
    cp[0].imageSubresource.layerCount = 1;
    cp[0].imageOffset.x = (int32_t)x0; cp[0].imageOffset.y = (int32_t)y0;
    cp[0].imageExtent.width = w; cp[0].imageExtent.height = h; cp[0].imageExtent.depth = 1;
    cp[1].bufferOffset = coff;
    cp[1].imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_1_BIT;
    cp[1].imageSubresource.layerCount = 1;
    cp[1].imageOffset.x = (int32_t)(x0 / 2); cp[1].imageOffset.y = (int32_t)(y0 / 2);
    cp[1].imageExtent.width = cw; cp[1].imageExtent.height = ch; cp[1].imageExtent.depth = 1;

    d->fn.ResetCommandBuffer(d->cmd_c, 0);
    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (d->fn.BeginCommandBuffer(d->cmd_c, &cbi) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    d->fn.CmdCopyImageToBuffer(d->cmd_c, img, *layout, d->rb, 2, cp);
    if (d->fn.EndCommandBuffer(d->cmd_c) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &d->cmd_c;
    if (wait_sem) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &d->sem;
        si.pWaitDstStageMask = &wait_stage;
    }
    d->fn.ResetFences(d->dv.dev, 1, &d->fence_c);
    if (d->fn.QueueSubmit(d->dv.copy_queue, 1, &si, d->fence_c) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    d->stats.submits++;
    if (d->fn.WaitForFences(d->dv.dev, 1, &d->fence_c, VK_TRUE, UINT64_MAX) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    memset(&fr, 0, sizeof fr);
    fr.width = w; fr.height = h; fr.bit_depth = d->depth;
    fr.y = d->rb_ptr; fr.c = d->rb_ptr + coff;
    fr.y_pitch = w * bps; fr.c_pitch = cw * 2 * bps;
    if (fg && d->grain) {   /* the device does not add film grain (the profile does not ask for it): the host does, on its copy */
        if (nmx_fg_apply(fg, w, h, d->rb_ptr, fr.y_pitch, d->rb_ptr + coff, fr.c_pitch))
            return NMX_VKDEC_ENOMEM;
    }
    d->stats.frames_shown++;
    return emit(ctx, &fr);
}

/* waits for a decode whose picture is not read back */
static int wait_decode(struct nmx_vkdec *d)
{
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    VkPipelineStageFlags st = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

    /* the decode signalled the semaphore: an empty submit waits on it and signals the fence */
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &d->sem;
    si.pWaitDstStageMask = &st;
    d->fn.ResetFences(d->dv.dev, 1, &d->fence_c);
    if (d->fn.QueueSubmit(d->dv.copy_queue, 1, &si, d->fence_c) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    return d->fn.WaitForFences(d->dv.dev, 1, &d->fence_c, VK_TRUE, UINT64_MAX) == VK_SUCCESS ? 0 : NMX_VKDEC_EVULKAN;
}

/* ---- AV1 ---- */

static int av1_set_params(struct nmx_vkdec *d)
{
    struct nmx_vk_av1_seq *vs = &d->vs;
    VkVideoDecodeAV1SessionParametersCreateInfoKHR ac = { VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_SESSION_PARAMETERS_CREATE_INFO_KHR };
    VkVideoSessionParametersCreateInfoKHR ci = { VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR };
    VkVideoSessionParametersKHR np = VK_NULL_HANDLE;

    nmx_vk_av1_sequence(&d->av1.seq, vs);
    ac.pStdSequenceHeader = &vs->hdr;
    ci.pNext = &ac;
    ci.videoSession = d->session;
    if (d->fn.CreateVideoSessionParametersKHR(d->dv.dev, &ci, 0, &np) != VK_SUCCESS)
        return NMX_VKDEC_EVULKAN;
    if (d->params)
        d->fn.DestroyVideoSessionParametersKHR(d->dv.dev, d->params, 0);
    d->params = np;
    d->av1_seq_params = d->av1.seq;
    d->av1_have_params = 1;
    return 0;
}

/* The film grain parameters of a frame as the synthesis wants them */
static void av1_fg_from(const Av1Seq *s, const Av1FilmGrain *g, struct nmx_fg *o)
{
    int i;

    memset(o, 0, sizeof(*o));
    o->seed = g->grain_seed;
    o->num_y = g->num_y_points; o->num_cb = g->num_cb_points; o->num_cr = g->num_cr_points;
    for (i = 0; i < 14; i++) { o->y_value[i] = g->point_y_value[i]; o->y_scaling[i] = g->point_y_scaling[i]; }
    for (i = 0; i < 10; i++) {
        o->cb_value[i] = g->point_cb_value[i]; o->cb_scaling[i] = g->point_cb_scaling[i];
        o->cr_value[i] = g->point_cr_value[i]; o->cr_scaling[i] = g->point_cr_scaling[i];
    }
    o->chroma_scaling_from_luma = g->chroma_scaling_from_luma;
    o->grain_scaling_minus_8 = g->grain_scaling_minus_8; o->ar_coeff_lag = g->ar_coeff_lag;
    for (i = 0; i < 24; i++) o->ar_y_plus_128[i] = g->ar_coeffs_y_plus_128[i];
    for (i = 0; i < 25; i++) { o->ar_cb_plus_128[i] = g->ar_coeffs_cb_plus_128[i]; o->ar_cr_plus_128[i] = g->ar_coeffs_cr_plus_128[i]; }
    o->ar_coeff_shift_minus_6 = g->ar_coeff_shift_minus_6; o->grain_scale_shift = g->grain_scale_shift;
    o->cb_mult = g->cb_mult; o->cb_luma_mult = g->cb_luma_mult; o->cb_offset = g->cb_offset;
    o->cr_mult = g->cr_mult; o->cr_luma_mult = g->cr_luma_mult; o->cr_offset = g->cr_offset;
    o->overlap_flag = g->overlap_flag; o->clip_to_restricted_range = g->clip_to_restricted_range;
    o->bit_depth = s->bit_depth; o->mono = s->mono_chrome; o->matrix_identity = (s->matrix_coefficients == 0);
}

static int av1_frame(struct nmx_vkdec *d, const uint8_t *data, size_t len, const Av1Frame *f, size_t fh_off, const Av1Tile *tiles,
                     const size_t *tile_base, int ntiles, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    struct nmx_vk_av1_pic *pic = &d->apic;
    VkVideoDecodeAV1PictureInfoKHR pi = { VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PICTURE_INFO_KHR };
    uint32_t off[AV1_MAX_TILES], size[AV1_MAX_TILES];
    int32_t names[7];
    int distinct[POOL], refs[POOL], nref = 0, ids[8], i, rc, cur;
    struct nmx_job job;
    uint32_t w = (uint32_t)f->upscaled_width, h = (uint32_t)f->frame_height;

    if (!d->av1_have_params || ntiles <= 0 || w > d->max_w || h > d->max_h)
        return NMX_VKDEC_EBITSTREAM;
    if (nmx_dpb_av1_names(&d->dpb, f, names, distinct) < 0)
        return NMX_VKDEC_EBITSTREAM;
    for (i = 0; i < NMX_DPB_POOL; i++)           /* the nine entries the AV1 and VP9 bookkeeping fills */
        if (distinct[i])
            refs[nref++] = i;
    for (i = 0; i < 8; i++)
        ids[i] = d->av1.ref[i].frame_id;
    nmx_vk_av1_picture(&d->av1.seq, f, ids, pic);
    /* the profile does not ask the device for film grain (filmGrainSupport is false), so none is applied there; the host adds it */
    pic->std.flags.apply_grain = 0;
    pic->std.pFilmGrain = 0;
    for (i = 0; i < ntiles; i++) {
        off[i] = (uint32_t)(tile_base[i] + tiles[i].offset);
        size[i] = (uint32_t)tiles[i].size;
    }
    pi.pStdPictureInfo = &pic->std;
    for (i = 0; i < 7; i++)
        pi.referenceNameSlotIndices[i] = names[i];
    pi.frameHeaderOffset = (uint32_t)fh_off;
    pi.tileCount = (uint32_t)ntiles;
    pi.pTileOffsets = off;
    pi.pTileSizes = size;

    cur = nmx_dpb_begin(&d->dpb);
    if (cur < 0)
        return NMX_VKDEC_ENOMEM;
    nmx_vk_av1_reference(f, &d->av1_ref[cur]);
    d->fg_on[cur] = f->fg.apply_grain && d->av1.seq.film_grain_params_present;
    if (d->fg_on[cur])
        av1_fg_from(&d->av1.seq, &f->fg, &d->fg[cur]);
    memset(&job, 0, sizeof job);
    job.pic_next = &pi; job.bits = data; job.bits_len = len; job.cur = cur; job.refs = refs; job.nrefs = nref; job.av1 = 1;
    job.w = w; job.h = h;
    rc = run_decode(d, &job);
    if (rc) {
        nmx_dpb_abort(&d->dpb);
        return rc;
    }
    d->stats.frames_decoded++;
    if (f->show_frame) {
        rc = read_back(d, d->coincide ? d->image[cur] : d->out_image, d->coincide ? &d->layout[cur] : &d->out_layout, w, h, 0, 0, 1, d->fg_on[cur] ? &d->fg[cur] : 0, emit, ctx);
    } else {
        rc = wait_decode(d);
    }
    nmx_dpb_finish(&d->dpb, (unsigned)f->refresh_frame_flags);
    {   /* av1_end_frame needs a mutable frame: it saves this frame's state into the reference slots */
        Av1Frame done = *f;

        av1_end_frame(&d->av1, &done);
    }
    return rc;
}

static int av1_decode(struct nmx_vkdec *d, const uint8_t *data, size_t len, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    Av1Frame *fp = &d->frame;
    Av1Tile *tiles = d->tiles, *tg = d->tg;
    size_t *tile_base = d->tile_base;
    size_t pos = 0, fh_off = 0;
    int have_header = 0, ntiles = 0, rc = 0;

    while (pos < len) {
        Av1Obu o;
        const uint8_t *pl;
        size_t pn;

        if (av1_obu(data + pos, len - pos, &o) < 0 || pos + o.header_len + o.payload_len > len)
            return NMX_VKDEC_EBITSTREAM;
        pl = data + pos + o.header_len;
        pn = o.payload_len;
        switch (o.type) {
        case AV1_OBU_SEQUENCE_HEADER: {
            Av1Seq s;

            if (av1_parse_sequence_header(&s, pl, pn) < 0)
                return NMX_VKDEC_EBITSTREAM;
            if (s.bit_depth != (int)d->depth || s.mono_chrome || !s.subsampling_x || !s.subsampling_y ||
                (uint32_t)s.max_frame_width_minus_1 + 1 > d->max_w || (uint32_t)s.max_frame_height_minus_1 + 1 > d->max_h)
                return NMX_VKDEC_EUNSUPPORTED;
            if (!d->av1_have_params || memcmp(&s, &d->av1_seq_params, sizeof s) != 0) {
                d->av1.seq = s;
                rc = av1_set_params(d);
                if (rc)
                    return rc;
            }
            break;
        }
        case AV1_OBU_TEMPORAL_DELIMITER:
            have_header = 0;
            break;
        case AV1_OBU_FRAME_HEADER:
        case AV1_OBU_REDUNDANT_FRAME_HEADER:
        case AV1_OBU_FRAME: {
            size_t hb = 0;

            if (have_header && o.type != AV1_OBU_FRAME)
                break;                          /* a redundant copy of the header already seen */
            memset(fp, 0, sizeof *fp);
            if (!d->av1_have_params || av1_parse_frame_header(&d->av1, pl, pn, fp, &hb) < 0)
                return NMX_VKDEC_EBITSTREAM;
            have_header = 1;
            ntiles = 0;
            fh_off = pos;
            if (fp->show_existing_frame) {
                int slot = d->dpb.ref[fp->frame_to_show_map_idx & 7];
                Av1Frame done = *fp;

                have_header = 0;
                if (slot < 0)
                    return NMX_VKDEC_EBITSTREAM;
                if (d->layout[slot] != VK_IMAGE_LAYOUT_GENERAL) {
                    /* a stored reference in the DPB layout: bring it to GENERAL on the decode queue before the copy */
                    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
                    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };

                    d->fn.ResetCommandBuffer(d->cmd_d, 0);
                    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                    d->fn.BeginCommandBuffer(d->cmd_d, &cbi);
                    barrier(d, d->cmd_d, d->image[slot], d->layout[slot], VK_IMAGE_LAYOUT_GENERAL);
                    d->fn.EndCommandBuffer(d->cmd_d);
                    si.commandBufferCount = 1; si.pCommandBuffers = &d->cmd_d;
                    si.signalSemaphoreCount = 1; si.pSignalSemaphores = &d->sem;
                    if (d->fn.QueueSubmit(d->dv.decode_queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS)
                        return NMX_VKDEC_EVULKAN;
                    d->layout[slot] = VK_IMAGE_LAYOUT_GENERAL;
                    rc = read_back(d, d->image[slot], &d->layout[slot], d->pool_w[slot], d->pool_h[slot], 0, 0, 1, d->fg_on[slot] ? &d->fg[slot] : 0, emit, ctx);
                } else {
                    rc = read_back(d, d->image[slot], &d->layout[slot], d->pool_w[slot], d->pool_h[slot], 0, 0, 0, d->fg_on[slot] ? &d->fg[slot] : 0, emit, ctx);
                }
                if (rc)
                    return rc;
                if (fp->frame_type == AV1_KEY_FRAME) {    /* a shown key frame refreshes every slot (7.21) */
                    int s2;

                    for (s2 = 0; s2 < 8; s2++)
                        d->dpb.ref[s2] = (int8_t)slot;
                    nmx_dpb_recount(&d->dpb);
                }
                av1_end_frame(&d->av1, &done);
                break;
            }
            if (o.type == AV1_OBU_FRAME) {
                int tg_start, n;
                bool last = false;

                n = av1_parse_tile_group(fp, pl + hb, pn - hb, tg, AV1_MAX_TILES, &tg_start, &last);
                if (n < 0)
                    return NMX_VKDEC_EBITSTREAM;
                for (int i = 0; i < n; i++) {
                    tiles[i] = tg[i];
                    tile_base[i] = pos + o.header_len + hb;
                }
                ntiles += n;
                if (last) {
                    rc = av1_frame(d, data, len, fp, fh_off, tiles, tile_base, ntiles, emit, ctx);
                    if (rc)
                        return rc;
                    have_header = 0;
                    ntiles = 0;
                }
            }
            break;
        }
        case AV1_OBU_TILE_GROUP: {
            int tg_start, n;
            bool last = false;

            if (!have_header)
                return NMX_VKDEC_EBITSTREAM;
            n = av1_parse_tile_group(fp, pl, pn, tg, AV1_MAX_TILES - ntiles, &tg_start, &last);
            if (n < 0)
                return NMX_VKDEC_EBITSTREAM;
            for (int i = 0; i < n; i++) {
                tiles[ntiles + i] = tg[i];
                tile_base[ntiles + i] = pos + o.header_len;
            }
            ntiles += n;
            if (last) {
                rc = av1_frame(d, data, len, fp, fh_off, tiles, tile_base, ntiles, emit, ctx);
                if (rc)
                    return rc;
                have_header = 0;
                ntiles = 0;
            }
            break;
        }
        default:
            break;
        }
        pos += o.header_len + o.payload_len;
    }
    return 0;
}

/* ---- VP9 ---- */

/* A sample is one frame, or a superframe: frames followed by an index (last byte 0b110xxxxx, then sizes) */
static int vp9_split(const uint8_t *d, size_t len, size_t off[8], size_t size[8])
{
    uint8_t m;
    size_t n, sz, idx, i, pos = 0;

    if (len == 0)
        return 0;
    m = d[len - 1];
    if ((m & 0xe0) == 0xc0) {
        n = (size_t)(m & 7) + 1;
        sz = (size_t)((m >> 3) & 3) + 1;
        idx = 2 + sz * n;
        if (len >= idx && d[len - idx] == m) {
            const uint8_t *p = d + len - idx + 1;

            for (i = 0; i < n; i++) {
                size_t s = 0, b;

                for (b = 0; b < sz; b++)
                    s |= (size_t)p[b] << (8 * b);
                p += sz;
                if (pos + s > len - idx)
                    return -1;
                off[i] = pos;
                size[i] = s;
                pos += s;
            }
            return (int)n;
        }
    }
    off[0] = 0;
    size[0] = len;
    return 1;
}

static int vp9_frame(struct nmx_vkdec *d, const uint8_t *fr, size_t flen, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    struct nmx_vk_vp9_pic *pic = &d->vpic;
    VkVideoDecodeVP9PictureInfoKHR pi = { VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_PICTURE_INFO_KHR };
    struct nmx_vp9_hdr h;
    int32_t names[3];
    int distinct[POOL], refs[POOL], nref = 0, i, rc, cur;
    struct nmx_job job;

    rc = nmx_vp9_parse(fr, (uint32_t)flen, d->vp9_refs, &h);
    if (rc)
        return NMX_VKDEC_EBITSTREAM;
    if (h.show_existing_frame) {
        int slot = d->dpb.ref[h.frame_to_show & 7];

        if (slot < 0)
            return NMX_VKDEC_EBITSTREAM;
        if (d->layout[slot] != VK_IMAGE_LAYOUT_GENERAL) {
            VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
            VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };

            d->fn.ResetCommandBuffer(d->cmd_d, 0);
            cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            d->fn.BeginCommandBuffer(d->cmd_d, &cbi);
            barrier(d, d->cmd_d, d->image[slot], d->layout[slot], VK_IMAGE_LAYOUT_GENERAL);
            d->fn.EndCommandBuffer(d->cmd_d);
            si.commandBufferCount = 1; si.pCommandBuffers = &d->cmd_d;
            si.signalSemaphoreCount = 1; si.pSignalSemaphores = &d->sem;
            if (d->fn.QueueSubmit(d->dv.decode_queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS)
                return NMX_VKDEC_EVULKAN;
            d->layout[slot] = VK_IMAGE_LAYOUT_GENERAL;
            return read_back(d, d->image[slot], &d->layout[slot], d->pool_w[slot], d->pool_h[slot], 0, 0, 1, 0, emit, ctx);
        }
        return read_back(d, d->image[slot], &d->layout[slot], d->pool_w[slot], d->pool_h[slot], 0, 0, 0, 0, emit, ctx);
    }
    if (h.bit_depth != d->depth || h.subsampling_x != 1 || h.subsampling_y != 1 || h.width > d->max_w || h.height > d->max_h)
        return NMX_VKDEC_EUNSUPPORTED;
    if (nmx_dpb_vp9_names(&d->dpb, &h, names, distinct) < 0)
        return NMX_VKDEC_EBITSTREAM;
    for (i = 0; i < NMX_DPB_POOL; i++)           /* the nine entries the AV1 and VP9 bookkeeping fills */
        if (distinct[i])
            refs[nref++] = i;
    nmx_vk_vp9_picture(&h, 0, 0, 0, pic);
    pi.pStdPictureInfo = &pic->std;
    for (i = 0; i < 3; i++)
        pi.referenceNameSlotIndices[i] = names[i];
    pi.uncompressedHeaderOffset = 0;
    pi.compressedHeaderOffset = h.uncompressed_bytes;
    pi.tilesOffset = h.uncompressed_bytes + h.header_size_in_bytes;
    if (pi.tilesOffset > flen)
        return NMX_VKDEC_EBITSTREAM;
    cur = nmx_dpb_begin(&d->dpb);
    if (cur < 0)
        return NMX_VKDEC_ENOMEM;
    memset(&job, 0, sizeof job);
    job.pic_next = &pi; job.bits = fr; job.bits_len = flen; job.cur = cur; job.refs = refs; job.nrefs = nref;
    job.w = h.width; job.h = h.height;
    rc = run_decode(d, &job);
    if (rc) {
        nmx_dpb_abort(&d->dpb);
        return rc;
    }
    d->stats.frames_decoded++;
    if (h.show_frame)
        rc = read_back(d, d->coincide ? d->image[cur] : d->out_image, d->coincide ? &d->layout[cur] : &d->out_layout, h.width, h.height, 0, 0, 1, 0, emit, ctx);
    else
        rc = wait_decode(d);
    nmx_dpb_finish(&d->dpb, h.refresh_frame_flags);
    nmx_vp9_update_refs(d->vp9_refs, &h);
    return rc;
}

/* ---- H.264 ---- */

/* The session parameters hold every sequence and picture parameter set received so far; a new set rebuilds them (the previous object is
   destroyed only after the new one exists, and no decode is in flight: the decoder is synchronous). */
static int h264_params(struct nmx_vkdec *d)
{
    VkVideoDecodeH264SessionParametersAddInfoKHR add = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR };
    VkVideoDecodeH264SessionParametersCreateInfoKHR h = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR };
    VkVideoSessionParametersCreateInfoKHR ci = { VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR };
    VkVideoSessionParametersKHR np = VK_NULL_HANDLE;
    struct nmx_vk_h264_sps *vs = calloc(NMX_H264_MAX_SPS, sizeof(*vs));
    struct nmx_vk_h264_pps *vp = calloc(NMX_H264_MAX_PPS, sizeof(*vp));
    StdVideoH264SequenceParameterSet *ss = calloc(NMX_H264_MAX_SPS, sizeof(*ss));
    StdVideoH264PictureParameterSet *ps = calloc(NMX_H264_MAX_PPS, sizeof(*ps));
    uint32_t i, ns = 0, np_ = 0;
    int rc = 0;

    if (!vs || !vp || !ss || !ps) {
        rc = NMX_VKDEC_ENOMEM;
        goto out;
    }
    for (i = 0; i < NMX_H264_MAX_SPS; i++)
        if (d->sps[i].valid) {
            nmx_vk_h264_sps(&d->sps[i], &vs[ns]);
            ss[ns] = vs[ns].std;
            ns++;
        }
    for (i = 0; i < NMX_H264_MAX_PPS; i++)
        if (d->pps[i].valid) {
            nmx_vk_h264_pps(&d->pps[i], &vp[np_]);
            ps[np_] = vp[np_].std;
            np_++;
        }
    add.stdSPSCount = ns; add.pStdSPSs = ss;
    add.stdPPSCount = np_; add.pStdPPSs = ps;
    h.maxStdSPSCount = NMX_H264_MAX_SPS; h.maxStdPPSCount = NMX_H264_MAX_PPS; h.pParametersAddInfo = &add;
    ci.pNext = &h;
    ci.videoSession = d->session;
    if (d->fn.CreateVideoSessionParametersKHR(d->dv.dev, &ci, 0, &np) != VK_SUCCESS) {
        rc = NMX_VKDEC_EVULKAN;
        goto out;
    }
    if (d->params)
        d->fn.DestroyVideoSessionParametersKHR(d->dv.dev, d->params, 0);
    d->params = np;
out:
    free(vs); free(vp); free(ss); free(ps);
    return rc;
}

static int h264_append(struct nmx_h264_pic *hp, const uint8_t *nal, uint32_t n)
{
    if (hp->len + n + 3 > hp->cap) {
        size_t nc = (hp->len + n + 3) * 2 + 4096;
        uint8_t *nb = realloc(hp->buf, nc);

        if (!nb)
            return NMX_VKDEC_ENOMEM;
        hp->buf = nb;
        hp->cap = nc;
    }
    hp->buf[hp->len] = 0; hp->buf[hp->len + 1] = 0; hp->buf[hp->len + 2] = 1;
    memcpy(hp->buf + hp->len + 3, nal, n);
    hp->len += n + 3;
    return 0;
}

/* Decodes the collected picture, hands it to emit, and updates the reference frames. */
static int h264_finish(struct nmx_vkdec *d, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    struct nmx_h264_pic *hp = &d->hp;
    const struct nmx_h264_slice *h = &hp->first;
    const struct nmx_h264_pps *pps;
    const struct nmx_h264_sps *sps;
    struct nmx_h264_state st;
    StdVideoDecodeH264ReferenceInfo ri[NMX_H264_MAX_REFS], setup;
    StdVideoDecodeH264PictureInfo pi;
    VkVideoDecodeH264PictureInfoKHR vpi = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PICTURE_INFO_KHR };
    struct nmx_h264_ref cur;
    struct nmx_job job;
    int refs[NMX_H264_MAX_REFS], nref = 0, i, rc, cp, used[POOL];
    int32_t poc[2];
    uint32_t maxfn, cw, ch, x0, y0, w, hh;

    if (!hp->have)
        return 0;
    hp->have = 0;
    pps = &d->pps[h->pps_id];
    sps = &d->sps[pps->sps_id];
    if (d->h264_dirty) {
        rc = h264_params(d);
        if (rc)
            return rc;
        d->h264_dirty = 0;
    }
    st = d->h264;
    maxfn = 1u << (sps->log2_max_frame_num_minus4 + 4);
    if (!h->idr) {
        int shorts, longs;

        nmx_h264_count_refs(&st, &shorts, &longs);
        if (!st.have_prev)
            return NMX_VKDEC_EBITSTREAM;            /* the stream does not start at an IDR picture: nothing to predict from */
        if (h->frame_num != st.prev_ref_frame_num && h->frame_num != (st.prev_ref_frame_num + 1) % maxfn)
            return NMX_VKDEC_EBITSTREAM;            /* a gap in frame_num: not concealed */
    }
    nmx_h264_poc(&st, sps, h, poc);
    memset(used, 0, sizeof used);
    for (i = 0; i < NMX_H264_MAX_REFS; i++)               /* the buffers of all frames still marked are taken, IDR or not, until the marking runs */
        if (d->h264.ref[i].used)
            used[d->h264.ref[i].pool] = 1;
    for (i = 0; !h->idr && i < NMX_H264_MAX_REFS; i++)         /* an IDR picture predicts from nothing: no reference slots */
        if (d->h264.ref[i].used) {
            refs[nref] = d->h264.ref[i].pool;
            nmx_vk_h264_reference(&d->h264.ref[i], &ri[nref]);
            nref++;
        }
    for (cp = 0; cp < d->slots && used[cp]; cp++)
        ;
    if (cp >= d->slots)
        return NMX_VKDEC_ENOMEM;
    cw = (sps->width_mbs_minus1 + 1) * 16;
    ch = (sps->height_map_units_minus1 + 1) * 16;
    x0 = 2 * sps->crop_left; y0 = 2 * sps->crop_top;                       /* 4:2:0 frame coding: CropUnitX = CropUnitY = 2 */
    w = cw - 2 * (sps->crop_left + sps->crop_right);
    hh = ch - 2 * (sps->crop_top + sps->crop_bottom);
    memset(&cur, 0, sizeof cur);
    cur.pool = cp; cur.frame_num = h->frame_num; cur.poc[0] = poc[0]; cur.poc[1] = poc[1];
    cur.long_term = h->idr && h->long_term_reference;
    nmx_vk_h264_reference(&cur, &setup);
    nmx_vk_h264_picture(h, hp->intra, poc, &pi, sps->id);
    vpi.pStdPictureInfo = &pi;
    vpi.sliceCount = hp->nslice;
    vpi.pSliceOffsets = hp->offs;
    memset(&job, 0, sizeof job);
    job.pic_next = &vpi; job.bits = hp->buf; job.bits_len = hp->len; job.cur = cp; job.refs = refs; job.nrefs = nref;
    job.h264_ref = ri; job.h264_setup = &setup; job.w = cw; job.h = ch;
    if ((uint32_t)nref > d->max_active)
        return NMX_VKDEC_EBITSTREAM;               /* more reference frames than the session was made for */
    rc = run_decode(d, &job);
    if (rc)
        return rc;
    d->stats.frames_decoded++;
    if ((uint64_t)x0 + w > cw || (uint64_t)y0 + hh > ch || !w || !hh)       /* the parser refuses such windows; this keeps read_back inside the image regardless */
        return NMX_VKDEC_EBITSTREAM;
    rc = read_back(d, d->coincide ? d->image[cp] : d->out_image, d->coincide ? &d->layout[cp] : &d->out_layout, w, hh, x0, y0, 1, 0, emit, ctx);
    if (rc == 0) {
        if (nmx_h264_mark(&st, sps, h, &cur) == 0)
            d->h264 = st;
        else
            rc = NMX_VKDEC_EBITSTREAM;
    }
    return rc;
}

static int h264_param_nal(struct nmx_vkdec *d, uint8_t type, const uint8_t *nal, uint32_t n)
{
    uint8_t *rb = malloc(n + 4);
    int rc;
    uint32_t m;

    if (!rb)
        return NMX_VKDEC_ENOMEM;
    m = nmx_nal_unescape(nal + 1, n - 1, rb);
    if (type == 7) {
        struct nmx_h264_sps s;

        rc = nmx_h264_parse_sps(rb, m, &s, 0, 0);
        if (rc == 0) {
            if (s.chroma_format_idc != 1 || s.separate_colour_plane || s.bit_depth_luma_minus8 + 8u != d->depth || s.bit_depth_chroma_minus8 + 8u != d->depth ||
                !s.frame_mbs_only || ((uint64_t)s.width_mbs_minus1 + 1) * 16 > d->max_w || ((uint64_t)s.height_map_units_minus1 + 1) * 16 > d->max_h) {
                rc = NMX_VKDEC_EUNSUPPORTED;
            } else if (memcmp(&d->sps[s.id], &s, sizeof(s)) != 0) {
                d->sps[s.id] = s;
                d->h264_dirty = 1;
                rc = 0;
            }
        } else {
            rc = NMX_VKDEC_EBITSTREAM;
        }
    } else {
        struct nmx_h264_pps p;

        rc = nmx_h264_parse_pps(rb, m, d->sps, &p, 0, 0);
        if (rc == 0) {
            if (memcmp(&d->pps[p.id], &p, sizeof(p)) != 0) {
                d->pps[p.id] = p;
                d->h264_dirty = 1;
            }
        } else {
            rc = rc == NMX_H264_EUNSUPPORTED ? NMX_VKDEC_EUNSUPPORTED : NMX_VKDEC_EBITSTREAM;
        }
    }
    free(rb);
    return rc;
}

static int h264_nal(struct nmx_vkdec *d, const uint8_t *nal, uint32_t n, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    struct nmx_h264_pic *hp = &d->hp;
    uint8_t type, ref_idc;
    int rc;

    if (n < 2)
        return 0;
    type = nal[0] & 31;
    ref_idc = (nal[0] >> 5) & 3;
    if (type == 7 || type == 8) {
        rc = h264_finish(d, emit, ctx);             /* a parameter set may change what the collected picture refers to */
        if (rc)
            return rc;
        return h264_param_nal(d, type, nal, n);
    }
    if (type == 1 || type == 5) {
        uint8_t *rb = malloc(n + 4);
        struct nmx_h264_slice h;
        uint32_t m;

        if (!rb)
            return NMX_VKDEC_ENOMEM;
        m = nmx_nal_unescape(nal + 1, n - 1, rb);
        rc = nmx_h264_parse_slice(rb, m, ref_idc, type, d->sps, d->pps, &h, 0, 0);
        free(rb);
        if (rc)
            return NMX_VKDEC_EBITSTREAM;
        if (h.redundant_pic_cnt)
            return 0;                               /* redundant coded pictures are for error recovery only */
        if (h.field_pic)
            return NMX_VKDEC_EUNSUPPORTED;
        if (hp->have && nmx_h264_new_picture(&hp->last, &h, &d->sps[d->pps[h.pps_id].sps_id])) {
            rc = h264_finish(d, emit, ctx);
            if (rc)
                return rc;
        }
        if (!hp->have) {
            hp->have = 1;
            hp->first = h;
            hp->nslice = 0;
            hp->len = 0;
            hp->intra = 1;
        }
        if (hp->nslice >= 1024)
            return NMX_VKDEC_EBITSTREAM;
        hp->offs[hp->nslice++] = (uint32_t)hp->len;
        if (h264_append(hp, nal, n))
            return NMX_VKDEC_ENOMEM;
        hp->intra &= (h.slice_type % 5 == NMX_H264_I || h.slice_type % 5 == NMX_H264_SI);
        hp->last = h;
    }
    return 0;                                       /* access unit delimiters, SEI, end of sequence and the rest do not matter here */
}

static int h264_decode(struct nmx_vkdec *d, const uint8_t *data, size_t len, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    size_t pos = 0;
    int rc = 0;

    if (d->nal_len) {                               /* length-prefixed NAL units (MP4 / avcC) */
        while (pos + d->nal_len <= len && !rc) {
            size_t n = 0, k;

            for (k = 0; k < d->nal_len; k++)
                n = (n << 8) | data[pos + k];
            pos += d->nal_len;
            if (n > len - pos)
                return NMX_VKDEC_EBITSTREAM;
            rc = h264_nal(d, data + pos, (uint32_t)n, emit, ctx);
            pos += n;
        }
    } else {                                        /* Annex B byte stream */
        while (pos + 3 <= len && !rc) {
            size_t s, e;

            if (!(data[pos] == 0 && data[pos + 1] == 0 && data[pos + 2] == 1)) {
                pos++;
                continue;
            }
            s = pos + 3;
            e = s;
            while (e + 2 < len && !(data[e] == 0 && data[e + 1] == 0 && (data[e + 2] == 1 || data[e + 2] == 0)))
                e++;
            if (e + 2 >= len)
                e = len;
            rc = h264_nal(d, data + s, (uint32_t)(e - s), emit, ctx);
            pos = e;
        }
    }
    if (!rc)
        rc = h264_finish(d, emit, ctx);
    else
        d->hp.have = 0;
    return rc;
}

/* ---- H.265 ---- */

static int h265_params(struct nmx_vkdec *d)
{
    VkVideoDecodeH265SessionParametersAddInfoKHR add = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_ADD_INFO_KHR };
    VkVideoDecodeH265SessionParametersCreateInfoKHR h = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_CREATE_INFO_KHR };
    VkVideoSessionParametersCreateInfoKHR ci = { VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR };
    VkVideoSessionParametersKHR np = VK_NULL_HANDLE;
    struct nmx_vk_h265_vps *vv = calloc(NMX_HEVC_MAX_VPS, sizeof(*vv));
    struct nmx_vk_h265_sps *vs = calloc(NMX_HEVC_MAX_SPS, sizeof(*vs));
    struct nmx_vk_h265_pps *vp = calloc(NMX_HEVC_MAX_PPS, sizeof(*vp));
    StdVideoH265VideoParameterSet *sv = calloc(NMX_HEVC_MAX_VPS, sizeof(*sv));
    StdVideoH265SequenceParameterSet *ss = calloc(NMX_HEVC_MAX_SPS, sizeof(*ss));
    StdVideoH265PictureParameterSet *ps = calloc(NMX_HEVC_MAX_PPS, sizeof(*ps));
    uint32_t i, nv = 0, ns = 0, np_ = 0;
    int rc = 0;

    if (!vv || !vs || !vp || !sv || !ss || !ps) {
        rc = NMX_VKDEC_ENOMEM;
        goto out;
    }
    for (i = 0; i < NMX_HEVC_MAX_VPS; i++)
        if (d->vps[i].valid) { nmx_vk_h265_vps(&d->vps[i], &vv[nv]); sv[nv] = vv[nv].std; nv++; }
    for (i = 0; i < NMX_HEVC_MAX_SPS; i++)
        if (d->hsps[i].valid) { nmx_vk_h265_sps(&d->hsps[i], &vs[ns]); ss[ns] = vs[ns].std; ns++; }
    for (i = 0; i < NMX_HEVC_MAX_PPS; i++)
        if (d->hpps[i].valid) { nmx_vk_h265_pps(&d->hpps[i], &d->hsps[d->hpps[i].sps_id], &vp[np_]); ps[np_] = vp[np_].std; np_++; }
    add.stdVPSCount = nv; add.pStdVPSs = sv;
    add.stdSPSCount = ns; add.pStdSPSs = ss;
    add.stdPPSCount = np_; add.pStdPPSs = ps;
    h.maxStdVPSCount = NMX_HEVC_MAX_VPS; h.maxStdSPSCount = NMX_HEVC_MAX_SPS; h.maxStdPPSCount = NMX_HEVC_MAX_PPS; h.pParametersAddInfo = &add;
    ci.pNext = &h;
    ci.videoSession = d->session;
    if (d->fn.CreateVideoSessionParametersKHR(d->dv.dev, &ci, 0, &np) != VK_SUCCESS) {
        rc = NMX_VKDEC_EVULKAN;
        goto out;
    }
    if (d->params)
        d->fn.DestroyVideoSessionParametersKHR(d->dv.dev, d->params, 0);
    d->params = np;
out:
    free(vv); free(vs); free(vp); free(sv); free(ss); free(ps);
    return rc;
}

static int h265_append(struct nmx_hevc_coll *hp, const uint8_t *nal, uint32_t n)
{
    if (hp->len + n + 3 > hp->cap) {
        size_t nc = (hp->len + n + 3) * 2 + 4096;
        uint8_t *nb = realloc(hp->buf, nc);

        if (!nb)
            return NMX_VKDEC_ENOMEM;
        hp->buf = nb;
        hp->cap = nc;
    }
    hp->buf[hp->len] = 0; hp->buf[hp->len + 1] = 0; hp->buf[hp->len + 2] = 1;
    memcpy(hp->buf + hp->len + 3, nal, n);
    hp->len += n + 3;
    return 0;
}

static int h265_finish(struct nmx_vkdec *d, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    struct nmx_hevc_coll *hp = &d->hq;
    const struct nmx_hevc_slice *h = &hp->first;
    const struct nmx_hevc_pps *pps;
    const struct nmx_hevc_sps *sps;
    struct nmx_hevc_state st;
    struct nmx_hevc_rpsout ro;
    StdVideoDecodeH265ReferenceInfo ri[NMX_HEVC_MAX_DPB], setup;
    StdVideoDecodeH265PictureInfo pi;
    VkVideoDecodeH265PictureInfoKHR vpi = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PICTURE_INFO_KHR };
    struct nmx_job job;
    uint8_t before[8], after[8], lt[8];
    struct nmx_hevc_pic cur;
    int refs[NMX_HEVC_MAX_DPB], nref = 0, i, rc, cp, used[POOL], no_rasl = 0, slot;
    int32_t poc;
    uint32_t x0, y0, w, hh;
    int is_rasl, slnr;

    if (!hp->have)
        return 0;
    hp->have = 0;
    pps = &d->hpps[h->pps_id];
    sps = &d->hsps[pps->sps_id];
    if (d->h265_dirty) {
        rc = h265_params(d);
        if (rc)
            return rc;
        d->h265_dirty = 0;
    }
    st = d->hevc;
    if (st.first_picture && !h->irap)
        return NMX_VKDEC_EBITSTREAM;                /* the stream does not start at a random access point */
    if (h->irap) {
        no_rasl = h->idr || (h->nal_type >= NMX_HEVC_BLA_W_LP && h->nal_type <= NMX_HEVC_BLA_N_LP) || st.first_picture;
        st.no_rasl_output = no_rasl;
    }
    is_rasl = h->nal_type == NMX_HEVC_RASL_N || h->nal_type == NMX_HEVC_RASL_R;
    if (is_rasl && st.no_rasl_output) {             /* RASL pictures after a random access point that starts the stream cannot be decoded */
        d->hevc = st;
        return 0;
    }
    poc = nmx_hevc_poc(&st, sps, h, h->irap && st.no_rasl_output);
    nmx_hevc_rps_apply(&st, sps, h, poc, h->irap && st.no_rasl_output, &ro);
    if (ro.missing)
        return NMX_VKDEC_EBITSTREAM;                /* a picture the set needs is not in the buffer: not concealed */
    memset(used, 0, sizeof used);
    for (i = 0; i < NMX_HEVC_MAX_DPB; i++)
        if (st.dpb[i].used) {
            used[st.dpb[i].pool] = 1;
            refs[nref] = st.dpb[i].pool;
            nmx_vk_h265_reference(&st.dpb[i], &ri[nref]);
            nref++;
        }
    for (cp = 0; cp < d->slots && used[cp]; cp++)
        ;
    if (cp >= d->slots)
        return NMX_VKDEC_ENOMEM;
    for (i = 0; i < 8; i++) {
        before[i] = ro.st_before[i] == 0xff ? 0xff : (uint8_t)st.dpb[ro.st_before[i]].pool;
        after[i] = ro.st_after[i] == 0xff ? 0xff : (uint8_t)st.dpb[ro.st_after[i]].pool;
        lt[i] = ro.lt_curr[i] == 0xff ? 0xff : (uint8_t)st.dpb[ro.lt_curr[i]].pool;
    }
    slnr = h->nal_type <= 14 && (h->nal_type & 1) == 0;
    memset(&cur, 0, sizeof cur);
    cur.pool = cp; cur.poc = poc;
    nmx_vk_h265_reference(&cur, &setup);
    nmx_vk_h265_picture(h, pps, sps, poc, !slnr, before, after, lt, &pi);
    vpi.pStdPictureInfo = &pi;
    vpi.sliceSegmentCount = hp->nslice;
    vpi.pSliceSegmentOffsets = hp->offs;
    memset(&job, 0, sizeof job);
    job.pic_next = &vpi; job.bits = hp->buf; job.bits_len = hp->len; job.cur = cp; job.refs = refs; job.nrefs = nref;
    job.h265_ref = ri; job.h265_setup = &setup; job.w = sps->width; job.h = sps->height;
    if ((uint32_t)nref > d->max_active)
        return NMX_VKDEC_EBITSTREAM;
    rc = run_decode(d, &job);
    if (rc)
        return rc;
    d->stats.frames_decoded++;
    x0 = 2 * sps->conf_left; y0 = 2 * sps->conf_top;                       /* 4:2:0: SubWidthC = SubHeightC = 2 */
    w = sps->width - 2 * (sps->conf_left + sps->conf_right);
    hh = sps->height - 2 * (sps->conf_top + sps->conf_bottom);
    if ((uint64_t)x0 + w > sps->width || (uint64_t)y0 + hh > sps->height || !w || !hh)   /* the parser refuses such windows; this keeps read_back inside the image regardless */
        return NMX_VKDEC_EBITSTREAM;
    if (h->pic_output_flag)
        rc = read_back(d, d->coincide ? d->image[cp] : d->out_image, d->coincide ? &d->layout[cp] : &d->out_layout, w, hh, x0, y0, 1, 0, emit, ctx);
    else
        rc = wait_decode(d);
    if (rc == 0) {
        slot = nmx_hevc_add(&st, cp, poc);
        if (slot < 0)
            return NMX_VKDEC_EBITSTREAM;
        st.first_picture = 0;
        d->hevc = st;
    }
    return rc;
}

static int h265_param_nal(struct nmx_vkdec *d, uint8_t type, const uint8_t *nal, uint32_t n)
{
    uint8_t *rb = malloc(n + 4);
    uint32_t m;
    int rc = 0;

    if (!rb)
        return NMX_VKDEC_ENOMEM;
    m = nmx_nal_unescape(nal + 2, n - 2, rb);
    if (type == NMX_HEVC_VPS) {
        struct nmx_hevc_vps v;

        if (nmx_hevc_parse_vps(rb, m, &v, 0, 0)) rc = NMX_VKDEC_EBITSTREAM;
        else if (v.id >= NMX_HEVC_MAX_VPS) rc = NMX_VKDEC_EBITSTREAM;
        else if (memcmp(&d->vps[v.id], &v, sizeof(v)) != 0) { d->vps[v.id] = v; d->h265_dirty = 1; }
    } else if (type == NMX_HEVC_SPS) {
        struct nmx_hevc_sps *s = malloc(sizeof(*s));

        if (!s) { free(rb); return NMX_VKDEC_ENOMEM; }
        rc = nmx_hevc_parse_sps(rb, m, s, 0, 0);
        if (rc) {
            rc = NMX_VKDEC_EBITSTREAM;
        } else if (s->ptl.profile_idc != 1 && s->ptl.profile_idc != 2) {
            rc = NMX_VKDEC_EUNSUPPORTED;            /* only Main and Main 10 */
        } else if (s->chroma_format_idc != 1 || s->separate_colour_plane || s->bit_depth_luma_minus8 + 8u != d->depth || s->bit_depth_chroma_minus8 + 8u != d->depth ||
                   s->width > d->max_w || s->height > d->max_h) {
            rc = NMX_VKDEC_EUNSUPPORTED;
        } else if (memcmp(&d->hsps[s->id], s, sizeof(*s)) != 0) {
            d->hsps[s->id] = *s;
            d->h265_dirty = 1;
        }
        free(s);
    } else {
        struct nmx_hevc_pps p;

        rc = nmx_hevc_parse_pps(rb, m, d->hsps, &p, 0, 0);
        if (rc) rc = NMX_VKDEC_EBITSTREAM;
        else if (memcmp(&d->hpps[p.id], &p, sizeof(p)) != 0) { d->hpps[p.id] = p; d->h265_dirty = 1; }
    }
    free(rb);
    return rc;
}

static int h265_nal(struct nmx_vkdec *d, const uint8_t *nal, uint32_t n, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    struct nmx_hevc_coll *hp = &d->hq;
    uint8_t type, layer, tid;
    int rc;

    if (n < 3)
        return 0;
    type = (nal[0] >> 1) & 63;
    layer = (uint8_t)(((nal[0] & 1) << 5) | (nal[1] >> 3));
    tid = (uint8_t)((nal[1] & 7) - 1);
    if (layer)
        return 0;                                   /* only the base layer */
    if (type == NMX_HEVC_VPS || type == NMX_HEVC_SPS || type == NMX_HEVC_PPS) {
        rc = h265_finish(d, emit, ctx);
        if (rc)
            return rc;
        return h265_param_nal(d, type, nal, n);
    }
    if (type == NMX_HEVC_EOS || type == NMX_HEVC_EOB) {
        rc = h265_finish(d, emit, ctx);
        d->hevc.first_picture = 1;
        return rc;
    }
    if (type <= 9 || (type >= 16 && type <= 21)) {
        uint8_t *rb = malloc(n + 4);
        struct nmx_hevc_slice h;
        uint32_t m;

        if (!rb)
            return NMX_VKDEC_ENOMEM;
        m = nmx_nal_unescape(nal + 2, n - 2, rb);
        rc = nmx_hevc_parse_slice(rb, m, type, tid, d->hsps, d->hpps, &h, 0, 0);
        free(rb);
        if (rc)
            return NMX_VKDEC_EBITSTREAM;
        if (h.first_slice_segment_in_pic) {
            rc = h265_finish(d, emit, ctx);         /* the previous picture is complete */
            if (rc)
                return rc;
            hp->have = 1;
            hp->first = h;
            hp->nslice = 0;
            hp->len = 0;
        } else if (!hp->have) {
            return 0;                               /* the rest of a picture that was dropped */
        }
        if (hp->nslice >= 1024)
            return NMX_VKDEC_EBITSTREAM;
        hp->offs[hp->nslice++] = (uint32_t)hp->len;
        if (h265_append(hp, nal, n))
            return NMX_VKDEC_ENOMEM;
    }
    return 0;
}

static int h265_decode(struct nmx_vkdec *d, const uint8_t *data, size_t len, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    size_t pos = 0;
    int rc = 0;

    if (d->nal_len) {
        while (pos + d->nal_len <= len && !rc) {
            size_t n = 0, k;

            for (k = 0; k < d->nal_len; k++)
                n = (n << 8) | data[pos + k];
            pos += d->nal_len;
            if (n > len - pos)
                return NMX_VKDEC_EBITSTREAM;
            rc = h265_nal(d, data + pos, (uint32_t)n, emit, ctx);
            pos += n;
        }
    } else {
        while (pos + 3 <= len && !rc) {
            size_t s, e;

            if (!(data[pos] == 0 && data[pos + 1] == 0 && data[pos + 2] == 1)) {
                pos++;
                continue;
            }
            s = pos + 3;
            e = s;
            while (e + 2 < len && !(data[e] == 0 && data[e + 1] == 0 && (data[e + 2] == 1 || data[e + 2] == 0)))
                e++;
            if (e + 2 >= len)
                e = len;
            rc = h265_nal(d, data + s, (uint32_t)(e - s), emit, ctx);
            pos = e;
        }
    }
    if (!rc)
        rc = h265_finish(d, emit, ctx);
    else
        d->hq.have = 0;
    return rc;
}

void nmx_vkdec_set_nal_length(struct nmx_vkdec *d, unsigned bytes) { d->nal_len = bytes <= 4 ? bytes : 4; }

int nmx_vkdec_decode(struct nmx_vkdec *d, const uint8_t *data, size_t len, int (*emit)(void *, const struct nmx_vkdec_frame *), void *ctx)
{
    if (!d || !data || !emit)
        return NMX_VKDEC_EARG;
    if (d->codec == NMX_VKDEC_AV1)
        return av1_decode(d, data, len, emit, ctx);
    if (d->codec == NMX_VKDEC_H264)
        return h264_decode(d, data, len, emit, ctx);
    if (d->codec == NMX_VKDEC_H265)
        return h265_decode(d, data, len, emit, ctx);
    {
        size_t off[8], size[8];
        int n = vp9_split(data, len, off, size), i, rc;

        if (n < 0)
            return NMX_VKDEC_EBITSTREAM;
        for (i = 0; i < n; i++) {
            rc = vp9_frame(d, data + off[i], size[i], emit, ctx);
            if (rc)
                return rc;
        }
    }
    return 0;
}
