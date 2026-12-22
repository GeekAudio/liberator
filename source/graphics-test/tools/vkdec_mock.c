/* A recording stand-in for the Vulkan device, for tools/test_vkdec_submit.py: implements the entry points video/nmx_vkdec.c calls,
   logs what matters for the decode, and checks that every object it creates is destroyed. Not shipped. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "nmx_vkdec.h"

static int mode_coincide = 1, mode_small, mode_noav1, mode_fmt, mode_slots = 32, vp9, h264, h265, depth = 8, nal_len;
static int created[16], destroyed[16];
enum { K_SESSION, K_PARAMS, K_IMAGE, K_VIEW, K_BUFFER, K_MEM, K_POOL, K_FENCE, K_SEM, K_N };
static const char *kname[] = { "session", "params", "image", "view", "buffer", "memory", "pool", "fence", "semaphore" };
static uintptr_t next_handle = 0x1000;
#define H(k, type) (created[k]++, (type)(next_handle += 16))

#define MAXOBJ 64
static uintptr_t images[MAXOBJ]; static int nimages;
static uintptr_t views[MAXOBJ]; static uintptr_t view_image[MAXOBJ]; static int nviews;
static uintptr_t bufs[MAXOBJ]; static uintptr_t buf_mem[MAXOBJ]; static int nbufs;
static uintptr_t mems[MAXOBJ]; static uint8_t *mem_ptr[MAXOBJ]; static size_t mem_size[MAXOBJ]; static int nmems;
static uintptr_t last_setup_view;

static int image_label(uintptr_t im) { for (int i = 0; i < nimages; i++) if (images[i] == im) return i; return -1; }
static void image_name(uintptr_t im, char *out) { int i = image_label(im); if (i >= 9) strcpy(out, "out"); else sprintf(out, "%d", i); }

static VkResult GetCaps(VkPhysicalDevice p, const VkVideoProfileInfoKHR *pr, VkVideoCapabilitiesKHR *c)
{
    if (mode_noav1 && (pr->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR || pr->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR || pr->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR)) return VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR;
    c->minCodedExtent.width = 16; c->minCodedExtent.height = 16;
    c->maxCodedExtent.width = mode_small ? 640 : 4096; c->maxCodedExtent.height = mode_small ? 480 : 4096;
    c->maxDpbSlots = mode_slots; c->maxActiveReferencePictures = 16;
    c->minBitstreamBufferOffsetAlignment = 256; c->minBitstreamBufferSizeAlignment = 64;
    VkVideoDecodeCapabilitiesKHR *dc = c->pNext;
    dc->flags = mode_coincide ? VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR : VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_DISTINCT_BIT_KHR;
    return VK_SUCCESS;
}
static VkResult GetFmt(VkPhysicalDevice p, const VkPhysicalDeviceVideoFormatInfoKHR *i, uint32_t *n, VkVideoFormatPropertiesKHR *f)
{
    if (mode_fmt) { *n = 1; f[0].format = VK_FORMAT_R8G8B8A8_UNORM; return VK_SUCCESS; }
    *n = 2; f[0].format = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM; f[1].format = VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16;
    return VK_SUCCESS;
}
static void GetMemProps(VkPhysicalDevice p, VkPhysicalDeviceMemoryProperties *m)
{
    memset(m, 0, sizeof *m); m->memoryTypeCount = 2;
    m->memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    m->memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
}
static VkResult CreateSession(VkDevice d, const VkVideoSessionCreateInfoKHR *c, const VkAllocationCallbacks *a, VkVideoSessionKHR *s)
{
    *s = H(K_SESSION, VkVideoSessionKHR);
    printf("open %s slots=%u refs=%u %ux%u\n", c->pVideoProfile->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR ? "av1" :
           c->pVideoProfile->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR ? "h264" :
           c->pVideoProfile->videoCodecOperation == VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR ? "h265" : "vp9", c->maxDpbSlots, c->maxActiveReferencePictures,
           c->maxCodedExtent.width, c->maxCodedExtent.height);
    return VK_SUCCESS;
}
static void DestroySession(VkDevice d, VkVideoSessionKHR s, const VkAllocationCallbacks *a) { destroyed[K_SESSION]++; }
static VkResult GetSessMem(VkDevice d, VkVideoSessionKHR s, uint32_t *n, VkVideoSessionMemoryRequirementsKHR *r)
{
    if (!r) { *n = 2; return VK_SUCCESS; }
    for (uint32_t i = 0; i < 2; i++) { r[i].memoryBindIndex = i; r[i].memoryRequirements.size = 4096; r[i].memoryRequirements.memoryTypeBits = 3; }
    return VK_SUCCESS;
}
static VkResult BindSessMem(VkDevice d, VkVideoSessionKHR s, uint32_t n, const VkBindVideoSessionMemoryInfoKHR *b) { return VK_SUCCESS; }
static VkResult CreateParams(VkDevice d, const VkVideoSessionParametersCreateInfoKHR *c, const VkAllocationCallbacks *a, VkVideoSessionParametersKHR *p)
{
    *p = H(K_PARAMS, VkVideoSessionParametersKHR);
    if (c->pNext && ((const VkBaseInStructure *)c->pNext)->sType == VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR) {
        const VkVideoDecodeH264SessionParametersCreateInfoKHR *h = c->pNext;
        const VkVideoDecodeH264SessionParametersAddInfoKHR *a = h->pParametersAddInfo;
        printf("params h264 sps=%u pps=%u", a->stdSPSCount, a->stdPPSCount);
        for (uint32_t i = 0; i < a->stdSPSCount; i++) {
            const StdVideoH264SequenceParameterSet *s = &a->pStdSPSs[i];
            printf(" [sps id=%u profile=%d level=%d chroma=%d %ux%u crop=%u,%u,%u,%u refs=%u poc=%d frame_num_bits=%u]", s->seq_parameter_set_id, (int)s->profile_idc, (int)s->level_idc, (int)s->chroma_format_idc,
                   s->pic_width_in_mbs_minus1 + 1, s->pic_height_in_map_units_minus1 + 1, s->frame_crop_left_offset, s->frame_crop_right_offset, s->frame_crop_top_offset, s->frame_crop_bottom_offset,
                   s->max_num_ref_frames, (int)s->pic_order_cnt_type, s->log2_max_frame_num_minus4 + 4u);
        }
        for (uint32_t i = 0; i < a->stdPPSCount; i++)
            printf(" [pps id=%u sps=%u cabac=%u t8x8=%u wp=%u wbi=%d]", a->pStdPPSs[i].pic_parameter_set_id, a->pStdPPSs[i].seq_parameter_set_id, a->pStdPPSs[i].flags.entropy_coding_mode_flag,
                   a->pStdPPSs[i].flags.transform_8x8_mode_flag, a->pStdPPSs[i].flags.weighted_pred_flag, (int)a->pStdPPSs[i].weighted_bipred_idc);
        printf("\n");
    } else if (c->pNext && ((const VkBaseInStructure *)c->pNext)->sType == VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_CREATE_INFO_KHR) {
        const VkVideoDecodeH265SessionParametersCreateInfoKHR *h = c->pNext;
        const VkVideoDecodeH265SessionParametersAddInfoKHR *a = h->pParametersAddInfo;
        printf("params h265 vps=%u sps=%u pps=%u", a->stdVPSCount, a->stdSPSCount, a->stdPPSCount);
        for (uint32_t i = 0; i < a->stdSPSCount; i++) {
            const StdVideoH265SequenceParameterSet *s = &a->pStdSPSs[i];
            printf(" [sps id=%u vps=%u profile=%d level=%d %ux%u conf=%u,%u,%u,%u depth=%u strps=%u lsb=%u scaling=%u]", s->sps_seq_parameter_set_id, s->sps_video_parameter_set_id,
                   (int)s->pProfileTierLevel->general_profile_idc, (int)s->pProfileTierLevel->general_level_idc, s->pic_width_in_luma_samples, s->pic_height_in_luma_samples,
                   s->conf_win_left_offset, s->conf_win_right_offset, s->conf_win_top_offset, s->conf_win_bottom_offset, s->bit_depth_luma_minus8 + 8u,
                   s->num_short_term_ref_pic_sets, s->log2_max_pic_order_cnt_lsb_minus4 + 4u, s->flags.scaling_list_enabled_flag);
        }
        for (uint32_t i = 0; i < a->stdPPSCount; i++)
            printf(" [pps id=%u sps=%u tiles=%u wp=%u sdh=%u]", a->pStdPPSs[i].pps_pic_parameter_set_id, a->pStdPPSs[i].pps_seq_parameter_set_id, a->pStdPPSs[i].flags.tiles_enabled_flag,
                   a->pStdPPSs[i].flags.weighted_pred_flag, a->pStdPPSs[i].flags.sign_data_hiding_enabled_flag);
        printf("\n");
    } else printf("params av1\n");
    return VK_SUCCESS;
}
static void DestroyParams(VkDevice d, VkVideoSessionParametersKHR p, const VkAllocationCallbacks *a) { destroyed[K_PARAMS]++; }
static VkResult CreateImage(VkDevice d, const VkImageCreateInfo *c, const VkAllocationCallbacks *a, VkImage *i)
{
    *i = H(K_IMAGE, VkImage); images[nimages++] = (uintptr_t)*i; return VK_SUCCESS;
}
static void DestroyImage(VkDevice d, VkImage i, const VkAllocationCallbacks *a) { destroyed[K_IMAGE]++; }
static void GetImgReq(VkDevice d, VkImage i, VkMemoryRequirements *r) { r->size = 1 << 20; r->alignment = 256; r->memoryTypeBits = 3; }
static VkResult BindImg(VkDevice d, VkImage i, VkDeviceMemory m, VkDeviceSize o) { return VK_SUCCESS; }
static VkResult CreateView(VkDevice d, const VkImageViewCreateInfo *c, const VkAllocationCallbacks *a, VkImageView *v)
{
    *v = H(K_VIEW, VkImageView); views[nviews] = (uintptr_t)*v; view_image[nviews++] = (uintptr_t)c->image; return VK_SUCCESS;
}
static void DestroyView(VkDevice d, VkImageView v, const VkAllocationCallbacks *a) { destroyed[K_VIEW]++; }
static VkResult CreateBuffer(VkDevice d, const VkBufferCreateInfo *c, const VkAllocationCallbacks *a, VkBuffer *b)
{
    *b = H(K_BUFFER, VkBuffer); bufs[nbufs++] = (uintptr_t)*b; return VK_SUCCESS;
}
static void DestroyBuffer(VkDevice d, VkBuffer b, const VkAllocationCallbacks *a) { destroyed[K_BUFFER]++; }
static void GetBufReq(VkDevice d, VkBuffer b, VkMemoryRequirements *r) { r->size = 8u << 20; r->alignment = 256; r->memoryTypeBits = 3; }
static VkResult BindBuf(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize o)
{
    for (int i = 0; i < nbufs; i++) if (bufs[i] == (uintptr_t)b) buf_mem[i] = (uintptr_t)m;
    return VK_SUCCESS;
}
static VkResult AllocMem(VkDevice d, const VkMemoryAllocateInfo *i, const VkAllocationCallbacks *a, VkDeviceMemory *m)
{
    *m = H(K_MEM, VkDeviceMemory); mems[nmems] = (uintptr_t)*m; mem_size[nmems] = (size_t)i->allocationSize; mem_ptr[nmems++] = 0; return VK_SUCCESS;
}
static void FreeMem(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a) { destroyed[K_MEM]++; }
static VkResult MapMem(VkDevice d, VkDeviceMemory m, VkDeviceSize o, VkDeviceSize s, VkMemoryMapFlags f, void **p)
{
    for (int i = 0; i < nmems; i++) if (mems[i] == (uintptr_t)m) { if (!mem_ptr[i]) mem_ptr[i] = calloc(1, mem_size[i]); *p = mem_ptr[i]; return VK_SUCCESS; }
    return VK_ERROR_MEMORY_MAP_FAILED;
}
static void UnmapMem(VkDevice d, VkDeviceMemory m) {}
static uint8_t *buf_ptr(uintptr_t b) { for (int i = 0; i < nbufs; i++) if (bufs[i] == b) for (int j = 0; j < nmems; j++) if (mems[j] == buf_mem[i]) return mem_ptr[j]; return 0; }
static VkResult CreatePool(VkDevice d, const VkCommandPoolCreateInfo *c, const VkAllocationCallbacks *a, VkCommandPool *p) { *p = H(K_POOL, VkCommandPool); return VK_SUCCESS; }
static void DestroyPool(VkDevice d, VkCommandPool p, const VkAllocationCallbacks *a) { destroyed[K_POOL]++; }
static VkResult AllocCmd(VkDevice d, const VkCommandBufferAllocateInfo *i, VkCommandBuffer *c) { *c = (VkCommandBuffer)(uintptr_t)(next_handle += 16); return VK_SUCCESS; }
static VkResult ResetCmd(VkCommandBuffer c, VkCommandBufferResetFlags f) { return VK_SUCCESS; }
static VkResult BeginCmd(VkCommandBuffer c, const VkCommandBufferBeginInfo *i) { return VK_SUCCESS; }
static VkResult EndCmd(VkCommandBuffer c) { return VK_SUCCESS; }
static void CmdBegin(VkCommandBuffer c, const VkVideoBeginCodingInfoKHR *b) {}
static void CmdEnd(VkCommandBuffer c, const VkVideoEndCodingInfoKHR *e) {}
static void CmdControl(VkCommandBuffer c, const VkVideoCodingControlInfoKHR *i) { if (i->flags & VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR) printf("reset\n"); }
static void CmdBarrier(VkCommandBuffer c, const VkDependencyInfo *d) {}

static uint8_t *buf_ptr(uintptr_t b);
static uint8_t *buf_ptr_of_decode(VkBuffer b) { return buf_ptr((uintptr_t)b); }
static void CmdDecode(VkCommandBuffer c, const VkVideoDecodeInfoKHR *di)
{
    char refs[128] = "", names[128] = "", extra[256] = "";
    const VkBaseInStructure *pn = di->pNext;

    for (uint32_t i = 0; i < di->referenceSlotCount; i++) sprintf(refs + strlen(refs), "%s%d", i ? "," : "", di->pReferenceSlots[i].slotIndex);
    if (!di->referenceSlotCount) strcpy(refs, "-");
    if (pn->sType == VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PICTURE_INFO_KHR) {
        const VkVideoDecodeAV1PictureInfoKHR *a = (const void *)pn;
        for (int i = 0; i < 7; i++) sprintf(names + strlen(names), "%s%d", i ? "," : "", a->referenceNameSlotIndices[i]);
        sprintf(extra, "av1 hdr=%u tiles=%u@", a->frameHeaderOffset, a->tileCount);
        for (uint32_t i = 0; i < a->tileCount; i++) sprintf(extra + strlen(extra), "%s%u+%u", i ? "," : "", a->pTileOffsets[i], a->pTileSizes[i]);
    } else if (pn->sType == VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PICTURE_INFO_KHR) {
        const VkVideoDecodeH264PictureInfoKHR *a = (const void *)pn;
        const StdVideoDecodeH264PictureInfo *pi = a->pStdPictureInfo;
        uint8_t *bits = buf_ptr_of_decode(di->srcBuffer);
        int sc_ok = 1;
        sprintf(extra, "h264 slices=%u fn=%u idr=%u ref=%u intra=%u sps=%u pps=%u poc=%d,%d offs=", a->sliceCount, pi->frame_num, pi->flags.IdrPicFlag, pi->flags.is_reference, pi->flags.is_intra,
                pi->seq_parameter_set_id, pi->pic_parameter_set_id, pi->PicOrderCnt[0], pi->PicOrderCnt[1]);
        for (uint32_t i = 0; i < a->sliceCount; i++) {
            sprintf(extra + strlen(extra), "%s%u", i ? "," : "", a->pSliceOffsets[i]);
            if (bits && !(bits[a->pSliceOffsets[i]] == 0 && bits[a->pSliceOffsets[i] + 1] == 0 && bits[a->pSliceOffsets[i] + 2] == 1)) sc_ok = 0;
        }
        sprintf(extra + strlen(extra), " startcodes=%s reffo=", sc_ok ? "ok" : "BAD");
        for (uint32_t i = 0; i < di->referenceSlotCount; i++) {
            const VkBaseInStructure *q = di->pReferenceSlots[i].pNext;
            if (q && q->sType == VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR) {
                const StdVideoDecodeH264ReferenceInfo *ri = ((const VkVideoDecodeH264DpbSlotInfoKHR *)q)->pStdReferenceInfo;
                sprintf(extra + strlen(extra), "%s%d:%u/%u/%d", i ? "," : "", di->pReferenceSlots[i].slotIndex, ri->FrameNum, ri->flags.used_for_long_term_reference, ri->PicOrderCnt[0]);
            }
        }
        strcpy(names, "-");
    } else if (pn->sType == VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PICTURE_INFO_KHR) {
        const VkVideoDecodeH265PictureInfoKHR *a = (const void *)pn;
        const StdVideoDecodeH265PictureInfo *pi = a->pStdPictureInfo;
        uint8_t *bits = buf_ptr_of_decode(di->srcBuffer);
        int sc_ok = 1;
        sprintf(extra, "h265 slices=%u poc=%d irap=%u idr=%u ref=%u pps=%u offs=", a->sliceSegmentCount, pi->PicOrderCntVal, pi->flags.IrapPicFlag, pi->flags.IdrPicFlag, pi->flags.IsReference,
                pi->pps_pic_parameter_set_id);
        for (uint32_t i = 0; i < a->sliceSegmentCount; i++) {
            sprintf(extra + strlen(extra), "%s%u", i ? "," : "", a->pSliceSegmentOffsets[i]);
            if (bits && !(bits[a->pSliceSegmentOffsets[i]] == 0 && bits[a->pSliceSegmentOffsets[i] + 1] == 0 && bits[a->pSliceSegmentOffsets[i] + 2] == 1)) sc_ok = 0;
        }
        sprintf(extra + strlen(extra), " startcodes=%s sets=", sc_ok ? "ok" : "BAD");
        for (int k = 0; k < 3; k++) {
            const uint8_t *l = k == 0 ? pi->RefPicSetStCurrBefore : k == 1 ? pi->RefPicSetStCurrAfter : pi->RefPicSetLtCurr;
            int any = 0;
            for (int i = 0; i < 8; i++) if (l[i] != 0xff) { sprintf(extra + strlen(extra), "%s%u", any ? "," : "", l[i]); any = 1; }
            strcat(extra, any ? (k < 2 ? "/" : "") : (k < 2 ? "-/" : "-"));
        }
        strcat(extra, " reffo=");
        for (uint32_t i = 0; i < di->referenceSlotCount; i++) {
            const VkBaseInStructure *q = di->pReferenceSlots[i].pNext;
            if (q && q->sType == VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_DPB_SLOT_INFO_KHR) {
                const StdVideoDecodeH265ReferenceInfo *ri = ((const VkVideoDecodeH265DpbSlotInfoKHR *)q)->pStdReferenceInfo;
                sprintf(extra + strlen(extra), "%s%d:%d/%u", i ? "," : "", di->pReferenceSlots[i].slotIndex, ri->PicOrderCntVal, ri->flags.used_for_long_term_reference);
            }
        }
        strcpy(names, "-");
    } else {
        const VkVideoDecodeVP9PictureInfoKHR *v = (const void *)pn;
        for (int i = 0; i < 3; i++) sprintf(names + strlen(names), "%s%d", i ? "," : "", v->referenceNameSlotIndices[i]);
        sprintf(extra, "vp9 unc=%u comp=%u tiles=%u", v->uncompressedHeaderOffset, v->compressedHeaderOffset, v->tilesOffset);
    }
    int out = 0;
    for (int i = 0; i < nviews; i++) if (views[i] == (uintptr_t)di->dstPictureResource.imageViewBinding) out = image_label(view_image[i]) >= 9;
    printf("decode setup=%d dst=%s refs=%s names=%s range=%llu off=%llu %s\n", di->pSetupReferenceSlot->slotIndex, out ? "out" : "setup", refs, names,
           (unsigned long long)di->srcBufferRange, (unsigned long long)di->srcBufferOffset, extra);
    (void)last_setup_view;
}
static void CmdCopy(VkCommandBuffer c, VkImage img, VkImageLayout l, VkBuffer b, uint32_t n, const VkBufferImageCopy *r)
{
    char nm[16]; image_name((uintptr_t)img, nm);
    int id = image_label((uintptr_t)img);
    uint8_t *p = buf_ptr((uintptr_t)b);
    printf("copy %s p0@%llu p1@%llu ext=%ux%u off=%d,%d\n", nm, (unsigned long long)r[0].bufferOffset, (unsigned long long)r[1].bufferOffset,
           r[0].imageExtent.width, r[0].imageExtent.height, r[0].imageOffset.x, r[0].imageOffset.y);
    if (p) {   /* the picture's identity becomes its pixels, so the emitted frame says which image it came from */
        memset(p + r[0].bufferOffset, 10 + id, (size_t)r[0].imageExtent.width * r[0].imageExtent.height);
        memset(p + r[1].bufferOffset, 100 + id, (size_t)r[1].imageExtent.width * r[1].imageExtent.height * 2);
    }
}
static VkResult CreateFence(VkDevice d, const VkFenceCreateInfo *c, const VkAllocationCallbacks *a, VkFence *f) { *f = H(K_FENCE, VkFence); return VK_SUCCESS; }
static void DestroyFence(VkDevice d, VkFence f, const VkAllocationCallbacks *a) { destroyed[K_FENCE]++; }
static VkResult ResetFences(VkDevice d, uint32_t n, const VkFence *f) { return VK_SUCCESS; }
static VkResult WaitFences(VkDevice d, uint32_t n, const VkFence *f, VkBool32 w, uint64_t t) { return VK_SUCCESS; }
static VkResult Submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) { return VK_SUCCESS; }
static VkResult CreateSem(VkDevice d, const VkSemaphoreCreateInfo *c, const VkAllocationCallbacks *a, VkSemaphore *s) { *s = H(K_SEM, VkSemaphore); return VK_SUCCESS; }
static void DestroySem(VkDevice d, VkSemaphore s, const VkAllocationCallbacks *a) { destroyed[K_SEM]++; }

static int emit(void *ctx, const struct nmx_vkdec_frame *f)
{
    printf("emit %ux%u ypitch=%u cpitch=%u depth=%u y0=%u c0=%u\n", f->width, f->height, f->y_pitch, f->c_pitch, f->bit_depth, f->y[0], f->c[0]);
    return 0;
}
static int hexv(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "av1c";
    struct nmx_vkfns fn;
    struct nmx_vkdev dv = { (VkPhysicalDevice)(uintptr_t)1, (VkDevice)(uintptr_t)2, (VkQueue)(uintptr_t)3, 0, (VkQueue)(uintptr_t)4, 1 };
    struct nmx_vkdec *dec = 0;
    static char line[1 << 23];
    int rc, codec = NMX_VKDEC_AV1;

    if (!strcmp(mode, "av1d")) mode_coincide = 0;
    if (!strcmp(mode, "small")) mode_small = 1;
    if (!strcmp(mode, "noav1")) mode_noav1 = 1;
    if (!strcmp(mode, "fmt")) mode_fmt = 1;
    if (!strcmp(mode, "fewslots")) mode_slots = 8;
    if (!strcmp(mode, "vp9c")) { vp9 = 1; codec = NMX_VKDEC_VP9; }
    if (!strncmp(mode, "h264", 4)) { h264 = 1; codec = NMX_VKDEC_H264; if (!strcmp(mode, "h264d")) mode_coincide = 0; if (!strcmp(mode, "h26410")) depth = 10;
        if (!strcmp(mode, "h264len")) nal_len = 4; if (!strcmp(mode, "h264few")) mode_slots = 9; }
    if (!strncmp(mode, "h265", 4)) { h265 = 1; codec = NMX_VKDEC_H265; if (!strcmp(mode, "h265d")) mode_coincide = 0; if (!strcmp(mode, "h26510")) depth = 10;
        if (!strcmp(mode, "h265len")) nal_len = 4; }
    if (!strcmp(mode, "noh265")) { h265 = 1; codec = NMX_VKDEC_H265; mode_noav1 = 1; }
    if (!strcmp(mode, "noh264")) { h264 = 1; codec = NMX_VKDEC_H264; mode_noav1 = 1; }
    memset(&fn, 0, sizeof fn);
#define S(n, f) fn.n = (void *)f
    S(GetPhysicalDeviceVideoCapabilitiesKHR, GetCaps); S(GetPhysicalDeviceVideoFormatPropertiesKHR, GetFmt); S(GetPhysicalDeviceMemoryProperties, GetMemProps);
    S(CreateVideoSessionKHR, CreateSession); S(DestroyVideoSessionKHR, DestroySession); S(GetVideoSessionMemoryRequirementsKHR, GetSessMem);
    S(BindVideoSessionMemoryKHR, BindSessMem); S(CreateVideoSessionParametersKHR, CreateParams); S(DestroyVideoSessionParametersKHR, DestroyParams);
    S(CreateImage, CreateImage); S(DestroyImage, DestroyImage); S(GetImageMemoryRequirements, GetImgReq); S(BindImageMemory, BindImg);
    S(CreateImageView, CreateView); S(DestroyImageView, DestroyView); S(CreateBuffer, CreateBuffer); S(DestroyBuffer, DestroyBuffer);
    S(GetBufferMemoryRequirements, GetBufReq); S(BindBufferMemory, BindBuf); S(AllocateMemory, AllocMem); S(FreeMemory, FreeMem);
    S(MapMemory, MapMem); S(UnmapMemory, UnmapMem); S(CreateCommandPool, CreatePool); S(DestroyCommandPool, DestroyPool);
    S(AllocateCommandBuffers, AllocCmd); S(ResetCommandBuffer, ResetCmd); S(BeginCommandBuffer, BeginCmd); S(EndCommandBuffer, EndCmd);
    S(CmdBeginVideoCodingKHR, CmdBegin); S(CmdEndVideoCodingKHR, CmdEnd); S(CmdControlVideoCodingKHR, CmdControl); S(CmdDecodeVideoKHR, CmdDecode);
    S(CmdPipelineBarrier2, CmdBarrier); S(CmdCopyImageToBuffer, CmdCopy); S(CreateFence, CreateFence); S(DestroyFence, DestroyFence);
    S(ResetFences, ResetFences); S(WaitForFences, WaitFences); S(QueueSubmit, Submit); S(CreateSemaphore, CreateSem); S(DestroySemaphore, DestroySem);
    rc = nmx_vkdec_open(&dec, &fn, &dv, codec, vp9 ? 1280 : 1920, vp9 ? 720 : (h264 || h265) ? 1088 : 1080, depth);
    if (!rc && nal_len) nmx_vkdec_set_nal_length(dec, (unsigned)nal_len);
    printf("open_rc=%d\n", rc);
    if (rc) return 0;
    while (fgets(line, sizeof line, stdin)) {
        static uint8_t buf[1 << 22]; size_t n = 0;
        for (char *p = line + 2; p[0] && p[1] && p[0] != '\n'; p += 2) buf[n++] = hexv(p[0]) * 16 + hexv(p[1]);
        rc = nmx_vkdec_decode(dec, buf, n, emit, 0);
        printf("rc=%d\n", rc);
    }
    nmx_vkdec_close(dec);
    for (int k = 0; k < K_N; k++) if (created[k] != destroyed[k]) printf("leak %s created=%d destroyed=%d\n", kname[k], created[k], destroyed[k]);
    return 0;
}
