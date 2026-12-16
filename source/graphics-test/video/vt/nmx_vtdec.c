/*
 * AV1 and VP9 decoders for VideoToolbox, on Vulkan video decode (RADV, ANV): registered through VTRegisterVideoDecoderWithInfo
 * so that AVFoundation, WebKit and ffmpeg apps get hardware decoding of the two royalty-free codecs on AMD and Intel GPUs.
 * Everything that is not the VideoToolbox interface is in nmx_vkdec.c, nmx_vkmap.h, nmx_vtsession.h and nmx_vidconv.h.
 * The decoder interface is Apple's plugin interface as WebKit declares it (video/vendor/webkit-spi).
 *
 * Switch: nothing is registered unless NMXVT is set to 1 in the environment of the process (the plugin sets it for the
 * AMD/Intel opt-in) and the device decodes the codec. NMXVT_VULKAN names the Vulkan loader; NMXVT_LOG=1 logs to stderr.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct CMBaseProtocolVTable CMBaseProtocolVTable;
typedef struct CMBaseProtocolTable CMBaseProtocolTable;
#include "VTVideoDecoderSPI.h"
#include "../nmx_vkctx.h"
#include "../nmx_vtsession.h"
#include "../nmx_vidconv.h"

extern CMBaseClassID VTVideoDecoderGetClassID(void);
extern CVPixelBufferPoolRef VTDecoderSessionGetPixelBufferPool(VTVideoDecoderSession);
extern OSStatus VTDecoderSessionSetPixelBufferAttributes(VTVideoDecoderSession, CFDictionaryRef);
extern CFDictionaryRef VTDecoderSessionGetDestinationPixelBufferAttributes(VTVideoDecoderSession);
extern OSStatus VTDecoderSessionEmitDecodedFrame(VTVideoDecoderSession, VTVideoDecoderFrame, OSStatus, VTDecodeInfoFlags, CVImageBufferRef);

#define DLOG(...) do { if (gLog) { fprintf(stderr, "nmxvt: " __VA_ARGS__); fputc('\n', stderr); } } while (0)
static int gLog;

typedef struct {
    pthread_mutex_t lock;
    VTVideoDecoderSession session;
    CMVideoFormatDescriptionRef fmt;
    uint32_t codec;                 /* NMX_VT_AV1, NMX_VT_VP9, NMX_VT_H264 or NMX_VT_HEVC */
    struct nmx_vkdec *dec;
    uint32_t w, h, depth;
    OSType pf;
    CFDictionaryRef colour;
    CVPixelBufferRef pending;       /* the last shown frame of the sample being decoded */
    OSStatus err;
    uint8_t *tmp; size_t tmpCap;    /* a sample in several pieces, flattened */
} DState;

static pthread_mutex_t gCtxLock = PTHREAD_MUTEX_INITIALIZER;
static struct nmx_vkctx *gCtx;      /* one Vulkan device for the process */
static int gCtxTried;

static struct nmx_vkctx *ctx_get(void)
{
    pthread_mutex_lock(&gCtxLock);
    if (!gCtx && !gCtxTried) {
        gCtxTried = 1;
        if (nmx_vkctx_open(&gCtx, getenv("NMXVT_VULKAN")))
            gCtx = NULL;
        DLOG("Vulkan device %s", gCtx ? "ready" : "not available");
    }
    pthread_mutex_unlock(&gCtxLock);
    return gCtx;
}

static DState *dstate(void *o) { return *(DState **)CMBaseObjectGetDerivedStorage((CMBaseObjectRef)o); }

static OSStatus b_invalidate(CMBaseObjectRef o)
{
    DState *s = dstate(o);
    pthread_mutex_lock(&s->lock);
    if (s->dec) { nmx_vkdec_close(s->dec); s->dec = NULL; }
    if (s->pending) { CVPixelBufferRelease(s->pending); s->pending = NULL; }
    if (s->colour) { CFRelease(s->colour); s->colour = NULL; }
    if (s->fmt) { CFRelease(s->fmt); s->fmt = NULL; }
    pthread_mutex_unlock(&s->lock);
    return noErr;
}
static void b_finalize(CMBaseObjectRef o)
{
    DState *s = dstate(o);
    if (!s) return;
    b_invalidate(o);
    free(s->tmp);
    pthread_mutex_destroy(&s->lock);
    free(s);
}
static CFStringRef b_desc(CMBaseObjectRef o) { (void)o; return CFSTR("nmx Vulkan video decoder"); }
static OSStatus b_copyProperty(CMBaseObjectRef o, CFStringRef key, CFAllocatorRef al, void *out)
{
    (void)o; (void)al;
    if (CFEqual(key, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder)) {
        *(CFTypeRef *)out = kCFBooleanTrue;
        return noErr;
    }
    return kCMBaseObjectError_ValueNotAvailable;
}
static OSStatus b_setProperty(CMBaseObjectRef o, CFStringRef key, CFTypeRef v) { (void)o; (void)key; (void)v; return noErr; }

/* The pixel buffer attributes of the session (our format, the size), and the colour attachments from the format description */
static OSStatus set_output(DState *s)
{
    OSStatus st;
    SInt32 pf = (SInt32)s->pf, w = (SInt32)s->w, h = (SInt32)s->h;
    CFNumberRef npf = CFNumberCreate(NULL, kCFNumberSInt32Type, &pf), nw = CFNumberCreate(NULL, kCFNumberSInt32Type, &w), nh = CFNumberCreate(NULL, kCFNumberSInt32Type, &h);
    CFDictionaryRef ios = CFDictionaryCreate(NULL, NULL, NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *k[] = { kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferWidthKey, kCVPixelBufferHeightKey, kCVPixelBufferIOSurfacePropertiesKey,
                        kCVPixelBufferMetalCompatibilityKey };
    const void *v[] = { npf, nw, nh, ios, kCFBooleanTrue };
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, k, v, 5, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    st = VTDecoderSessionSetPixelBufferAttributes(s->session, attrs);
    CFRelease(attrs); CFRelease(ios); CFRelease(npf); CFRelease(nw); CFRelease(nh);
    if (s->colour) { CFRelease(s->colour); s->colour = NULL; }
    {
        CFMutableDictionaryRef col = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const CFStringRef ck[] = { kCMFormatDescriptionExtension_ColorPrimaries, kCMFormatDescriptionExtension_TransferFunction,
                                   kCMFormatDescriptionExtension_YCbCrMatrix, kCMFormatDescriptionExtension_MasteringDisplayColorVolume,
                                   kCMFormatDescriptionExtension_ContentLightLevelInfo };
        int i;

        for (i = 0; i < 5; i++) {
            CFTypeRef x = CMFormatDescriptionGetExtension(s->fmt, ck[i]);

            if (x) CFDictionarySetValue(col, ck[i], x);
        }
        s->colour = col;
    }
    return st;
}

static int on_frame_ignore(void *ctx, const struct nmx_vkdec_frame *f) { (void)ctx; (void)f; return 0; }

static OSStatus d_startSession(VTVideoDecoderRef o, VTVideoDecoderSession session, CMVideoFormatDescriptionRef fmt)
{
    DState *s = dstate(o);
    struct nmx_vt_config c;
    struct nmx_vt_avcc avcc;
    struct nmx_vt_hvcc hvcc;
    CFDictionaryRef atoms = CMFormatDescriptionGetExtension(fmt, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    CFDataRef box = NULL;
    CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(fmt);
    struct nmx_vkctx *ctx;
    OSStatus st;
    uint32_t w = (uint32_t)dim.width, h = (uint32_t)dim.height;
    int rc;

    pthread_mutex_lock(&s->lock);
    s->session = session;
    s->fmt = (CMVideoFormatDescriptionRef)CFRetain(fmt);
    if (atoms && CFGetTypeID(atoms) == CFDictionaryGetTypeID())
        box = CFDictionaryGetValue(atoms, s->codec == NMX_VT_AV1 ? CFSTR("av1C") : s->codec == NMX_VT_H264 ? CFSTR("avcC") : s->codec == NMX_VT_HEVC ? CFSTR("hvcC") : CFSTR("vpcC"));
    if (!box || CFGetTypeID(box) != CFDataGetTypeID()) {
        DLOG("no configuration box: the format cannot be checked");
        pthread_mutex_unlock(&s->lock);
        return kVTVideoDecoderUnsupportedDataFormatErr;
    }
    if (s->codec == NMX_VT_H264)
        rc = nmx_vt_from_avcc(CFDataGetBytePtr(box), (uint32_t)CFDataGetLength(box), &c, &avcc);
    else if (s->codec == NMX_VT_HEVC)
        rc = nmx_vt_from_hvcc(CFDataGetBytePtr(box), (uint32_t)CFDataGetLength(box), &c, &hvcc);
    else
        rc = s->codec == NMX_VT_AV1 ? nmx_vt_from_av1c(CFDataGetBytePtr(box), (uint32_t)CFDataGetLength(box), &c)
                                    : nmx_vt_from_vpcc(CFDataGetBytePtr(box), (uint32_t)CFDataGetLength(box), &c);
    if (rc || !c.pixel_format) {
        DLOG("not decoded here: %s", rc ? "bad configuration box" : c.why);
        pthread_mutex_unlock(&s->lock);
        return kVTVideoDecoderUnsupportedDataFormatErr;
    }
    if (s->codec == NMX_VT_H264 || s->codec == NMX_VT_HEVC) {   /* the coded size of the sequence parameter set (the picture is cropped to the format description's size) */
        if (c.width > w) w = c.width;
        if (c.height > h) h = c.height;
    }
    if (c.have_sequence) {      /* the session is sized for the largest frame the stream can have */
        if (c.seq.max_frame_width > w) w = c.seq.max_frame_width;
        if (c.seq.max_frame_height > h) h = c.seq.max_frame_height;
    }
    s->depth = c.bit_depth;
    s->pf = (OSType)(c.pixel_format == NMX_CV_420V ? kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange :
                     c.pixel_format == NMX_CV_420F ? kCVPixelFormatType_420YpCbCr8BiPlanarFullRange :
                     c.pixel_format == NMX_CV_X420 ? kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange :
                                                     kCVPixelFormatType_420YpCbCr10BiPlanarFullRange);
    s->w = (uint32_t)dim.width; s->h = (uint32_t)dim.height;
    ctx = ctx_get();
    if (!ctx) {
        pthread_mutex_unlock(&s->lock);
        return kVTVideoDecoderMalfunctionErr;
    }
    rc = nmx_vkdec_open(&s->dec, nmx_vkctx_fns(ctx), nmx_vkctx_dev(ctx), s->codec == NMX_VT_AV1 ? NMX_VKDEC_AV1 : s->codec == NMX_VT_H264 ? NMX_VKDEC_H264 : s->codec == NMX_VT_HEVC ? NMX_VKDEC_H265 : NMX_VKDEC_VP9, w, h, s->depth);
    if (rc) {
        DLOG("the device declines %ux%u %u-bit: %d", w, h, s->depth, rc);
        pthread_mutex_unlock(&s->lock);
        return rc == NMX_VKDEC_EUNSUPPORTED ? kVTVideoDecoderUnsupportedDataFormatErr : kVTVideoDecoderMalfunctionErr;
    }
    if (s->codec == NMX_VT_H264) {   /* the parameter sets of the avcC box go in first, as length-prefixed NAL units */
        unsigned i, k;
        uint8_t *pb;
        size_t total = 0, o = 0;

        nmx_vkdec_set_nal_length(s->dec, avcc.nal_len);
        for (i = 0; i < avcc.nsps; i++) total += avcc.nal_len + avcc.sps_len[i];
        for (i = 0; i < avcc.npps; i++) total += avcc.nal_len + avcc.pps_len[i];
        pb = malloc(total ? total : 1);
        if (!pb) { pthread_mutex_unlock(&s->lock); return kVTAllocationFailedErr; }
        for (i = 0; i < avcc.nsps + avcc.npps; i++) {
            const uint8_t *nal = i < avcc.nsps ? avcc.sps[i] : avcc.pps[i - avcc.nsps];
            uint32_t nl = i < avcc.nsps ? avcc.sps_len[i] : avcc.pps_len[i - avcc.nsps];

            for (k = 0; k < avcc.nal_len; k++) pb[o++] = (uint8_t)(nl >> (8 * (avcc.nal_len - 1 - k)));
            memcpy(pb + o, nal, nl);
            o += nl;
        }
        rc = nmx_vkdec_decode(s->dec, pb, o, on_frame_ignore, s);
        free(pb);
        if (rc) { DLOG("the avcC parameter sets were refused: %d", rc); pthread_mutex_unlock(&s->lock); return kVTVideoDecoderUnsupportedDataFormatErr; }
    }
    if (s->codec == NMX_VT_HEVC) {   /* the video, sequence and picture parameter sets of the hvcC box go in first, as length-prefixed NAL units */
        unsigned i, k;
        uint8_t *pb;
        size_t total = 0, o = 0;

        nmx_vkdec_set_nal_length(s->dec, hvcc.nal_len);
        for (i = 0; i < hvcc.n; i++) total += hvcc.nal_len + hvcc.len[i];
        pb = malloc(total ? total : 1);
        if (!pb) { pthread_mutex_unlock(&s->lock); return kVTAllocationFailedErr; }
        for (i = 0; i < hvcc.n; i++) {
            for (k = 0; k < hvcc.nal_len; k++) pb[o++] = (uint8_t)(hvcc.len[i] >> (8 * (hvcc.nal_len - 1 - k)));
            memcpy(pb + o, hvcc.nal[i], hvcc.len[i]);
            o += hvcc.len[i];
        }
        rc = nmx_vkdec_decode(s->dec, pb, o, on_frame_ignore, s);
        free(pb);
        if (rc) { DLOG("the hvcC parameter sets were refused: %d", rc); pthread_mutex_unlock(&s->lock); return kVTVideoDecoderUnsupportedDataFormatErr; }
    }
    st = set_output(s);
    pthread_mutex_unlock(&s->lock);
    return st;
}

static int on_frame(void *ctx, const struct nmx_vkdec_frame *f)
{
    DState *s = ctx;
    CVPixelBufferRef pb = NULL;
    CVPixelBufferPoolRef pool;
    uint8_t *dy, *dc;

    if (f->width != s->w || f->height != s->h) {   /* a new frame size: new buffer attributes so that nothing is scaled */
        s->w = f->width; s->h = f->height;
        set_output(s);
    }
    pool = VTDecoderSessionGetPixelBufferPool(s->session);
    if (!pool || CVPixelBufferPoolCreatePixelBuffer(NULL, pool, &pb) || !pb) {
        s->err = kVTVideoDecoderMalfunctionErr;
        return 0;
    }
    CVPixelBufferLockBaseAddress(pb, 0);
    dy = CVPixelBufferGetBaseAddressOfPlane(pb, 0);
    dc = CVPixelBufferGetBaseAddressOfPlane(pb, 1);
    if (nmx_vc_repack_nv12(f->width, f->height, f->bit_depth, f->y, f->y_pitch, f->c, f->c_pitch, dy,
                           (uint32_t)CVPixelBufferGetBytesPerRowOfPlane(pb, 0), dc, (uint32_t)CVPixelBufferGetBytesPerRowOfPlane(pb, 1)))
        s->err = kVTVideoDecoderMalfunctionErr;
    CVPixelBufferUnlockBaseAddress(pb, 0);
    if (s->colour)
        CVBufferSetAttachments(pb, s->colour, kCVAttachmentMode_ShouldPropagate);
    if (s->pending)
        CVPixelBufferRelease(s->pending);
    s->pending = pb;
    return 0;
}

static OSStatus d_decodeFrame(VTVideoDecoderRef o, VTVideoDecoderFrame frame, CMSampleBufferRef sb, VTDecodeFrameFlags flags, VTDecodeInfoFlags *info)
{
    DState *s = dstate(o);
    CMBlockBufferRef bb = CMSampleBufferGetDataBuffer(sb);
    size_t len = bb ? CMBlockBufferGetDataLength(bb) : 0, avail = 0;
    char *p = NULL;
    OSStatus res = noErr;
    int rc;

    (void)flags;
    if (info) *info = 0;
    pthread_mutex_lock(&s->lock);
    s->err = noErr;
    if (!len || !s->dec) res = kVTVideoDecoderBadDataErr;
    else if (CMBlockBufferGetDataPointer(bb, 0, &avail, NULL, &p) || avail < len) {
        if (s->tmpCap < len) { free(s->tmp); s->tmp = malloc(len); s->tmpCap = s->tmp ? len : 0; }
        if (!s->tmp || CMBlockBufferCopyDataBytes(bb, 0, len, s->tmp)) res = kVTVideoDecoderBadDataErr; else p = (char *)s->tmp;
    }
    if (!res) {
        rc = nmx_vkdec_decode(s->dec, (const uint8_t *)p, len, on_frame, s);
        if (rc == NMX_VKDEC_EBITSTREAM) res = kVTVideoDecoderBadDataErr;
        else if (rc == NMX_VKDEC_EUNSUPPORTED) res = kVTVideoDecoderUnsupportedDataFormatErr;
        else if (rc) res = kVTVideoDecoderMalfunctionErr;
        if (!res) res = s->err;
    }
    {
        CVPixelBufferRef pending = s->pending, pb = res ? NULL : pending;
        VTDecodeInfoFlags fl = (!res && !pb) ? kVTDecodeInfo_FrameDropped : 0;   /* a sample that shows nothing (a hidden frame) */

        s->pending = NULL;
        pthread_mutex_unlock(&s->lock);
        VTDecoderSessionEmitDecodedFrame(s->session, frame, res, fl, pb);
        if (pending) CVPixelBufferRelease(pending);
    }
    return res;
}

static OSStatus d_copySupported(VTVideoDecoderRef o, CFDictionaryRef *out)
{
    const void *pk[] = { kVTPropertyTypeKey, kVTPropertyReadWriteStatusKey };
    const void *pv[] = { kVTPropertyType_Boolean, kVTPropertyReadWriteStatus_ReadOnly };
    CFDictionaryRef ro = CFDictionaryCreate(NULL, pk, pv, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *k[] = { kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder };
    const void *v[] = { ro };

    (void)o;
    *out = CFDictionaryCreate(NULL, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(ro);
    return noErr;
}
static OSStatus d_setProperties(VTVideoDecoderRef o, CFDictionaryRef d) { (void)o; (void)d; return noErr; }
static OSStatus d_copySerializable(VTVideoDecoderRef o, CFAllocatorRef al, CFDictionaryRef *out)
{
    (void)o; (void)al;
    if (out) *out = CFDictionaryCreate(NULL, NULL, NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    return noErr;
}
static Boolean d_canAccept(VTVideoDecoderRef o, CMFormatDescriptionRef f) { (void)o; (void)f; return false; }
static OSStatus d_finishDelayed(VTVideoDecoderRef o) { (void)o; return noErr; }   /* decoding is synchronous: nothing is delayed */

// CMBaseClass is packed to 4 bytes (CoreMedia's layout), so its function pointers sit at offsets 12 + 8n. Held 4 bytes
// into an 8-byte-aligned wrapper they fall on 8-byte boundaries, which lets the linker bind them with chained fixups;
// the class itself is unchanged.
static const struct { uint32_t pad; CMBaseClass c; } __attribute__((aligned(8))) gBaseHeld = { 0, { .version = 1, .derivedStorageSize = sizeof(void *), .invalidate = b_invalidate, .finalize = b_finalize,
                                   .copyDebugDescription = b_desc, .copyProperty = b_copyProperty, .setProperty = b_setProperty } };
// packed to 4 bytes like CMBaseClass above: the same 8-byte-aligned wrapper puts its function pointers (offsets 4 + 8n) on
// 8-byte boundaries; the table itself is unchanged.
static const struct { uint32_t pad; VTVideoDecoderClass c; } __attribute__((aligned(8))) gClassHeld = { 0, { .version = 1, .startSession = d_startSession, .decodeFrame = d_decodeFrame,
                                            .copySupportedPropertyDictionary = (VTVideoDecoderFunction_TBD)d_copySupported,
                                            .setProperties = (VTVideoDecoderFunction_TBD)d_setProperties,
                                            .copySerializableProperties = (VTVideoDecoderFunction_TBD)d_copySerializable,
                                            .canAcceptFormatDescription = (VTVideoDecoderFunction_TBD)d_canAccept,
                                            .finishDelayedFrames = (VTVideoDecoderFunction_TBD)d_finishDelayed } };
static const VTVideoDecoderVTable gVT = { .base = { NULL, &gBaseHeld.c }, .videoDecoderClass = &gClassHeld.c };

static OSStatus create_instance(FourCharCode codec, CFAllocatorRef al, VTVideoDecoderRef *out)
{
    CMBaseObjectRef obj = NULL;
    OSStatus st;
    DState *s;

    if (codec != NMX_VT_AV1 && codec != NMX_VT_VP9 && codec != NMX_VT_H264 && codec != NMX_VT_HEVC)
        return kVTCouldNotFindVideoDecoderErr;
    st = CMDerivedObjectCreate(al, &gVT.base, VTVideoDecoderGetClassID(), &obj);
    if (st) return st;
    s = calloc(1, sizeof(*s));
    if (!s) return kVTAllocationFailedErr;
    pthread_mutex_init(&s->lock, NULL);
    s->codec = codec;
    *(DState **)CMBaseObjectGetDerivedStorage(obj) = s;
    *out = (VTVideoDecoderRef)obj;
    return noErr;
}

/* Registers the decoders the device has. rating: above VideoToolbox's own software decoders. Returns noErr when at least one
   codec was registered. */
__attribute__((visibility("default"))) OSStatus NMXVT_Register(int rating)
{
    typedef OSStatus (*RegFn)(FourCharCode, CFDictionaryRef, void *);
    typedef void (*SuppFn)(CMVideoCodecType);
    RegFn reg;
    SuppFn supp;
    struct nmx_vkctx *ctx;
    unsigned codecs;
    OSStatus st = kVTCouldNotFindVideoDecoderErr;
    int i;
    CFNumberRef nr;
    const char *on = getenv("NMXVT");

    gLog = getenv("NMXVT_LOG") != NULL;
    Boolean hw_h264, hw_hevc;
    if (!on || strcmp(on, "1"))
        return kVTCouldNotFindVideoDecoderErr;                  /* default off: the switch decides */
    hw_h264 = VTIsHardwareDecodeSupported(kCMVideoCodecType_H264);   /* asked before ours is registered */
    hw_hevc = VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC);
    reg = (RegFn)dlsym(RTLD_DEFAULT, "VTRegisterVideoDecoderWithInfo");
    supp = (SuppFn)dlsym(RTLD_DEFAULT, "VTRegisterSupplementalVideoDecoderIfAvailable");
    if (!reg) return kVTCouldNotFindVideoDecoderErr;
    ctx = ctx_get();
    if (!ctx) return kVTCouldNotFindVideoDecoderErr;
    codecs = nmx_vkctx_codecs(ctx);
    nr = CFNumberCreate(NULL, kCFNumberIntType, &rating);
    for (i = 0; i < 4; i++) {
        FourCharCode c = i == 0 ? NMX_VT_AV1 : i == 1 ? NMX_VT_VP9 : i == 2 ? NMX_VT_H264 : NMX_VT_HEVC;
        const char *id = i == 0 ? "com.nullmoth.nmxvt.av1" : i == 1 ? "com.nullmoth.nmxvt.vp9" : i == 2 ? "com.nullmoth.nmxvt.h264" : "com.nullmoth.nmxvt.hevc";
        const char *name = i == 0 ? "Vulkan video - AV1" : i == 1 ? "Vulkan video - VP9" : i == 2 ? "Vulkan video - H.264" : "Vulkan video - H.265";
        CFStringRef cid, cn;
        CFDictionaryRef info;
        const void *k[] = { CFSTR("CMClassImplementationID"), CFSTR("CMClassImplementationName"), CFSTR("VTRating"), CFSTR("VTIsHardwareAccelerated") };
        const void *v[4];

        if (!(codecs & (1u << i)))
            continue;
        if (c == NMX_VT_H264 && hw_h264)    /* Apple's own hardware decoder wins wherever the system has one: this decoder is only for Macs without */
            continue;
        if (c == NMX_VT_HEVC && hw_hevc)    /* the same for H.265 */
            continue;
        cid = CFStringCreateWithCString(NULL, id, kCFStringEncodingUTF8);
        cn = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
        v[0] = cid; v[1] = cn; v[2] = nr; v[3] = kCFBooleanTrue;
        info = CFDictionaryCreate(NULL, k, v, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        if (!reg(c, info, (void *)create_instance)) {
            st = noErr;
            if (supp && c != NMX_VT_H264 && c != NMX_VT_HEVC) supp(c);      /* VideoToolbox offers AV1 and VP9 decoders only to a process that opted in */
        }
        DLOG("registered %s", id);
        CFRelease(info); CFRelease(cid); CFRelease(cn);
    }
    CFRelease(nr);
    return st;
}
