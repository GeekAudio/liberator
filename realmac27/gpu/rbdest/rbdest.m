// rbdest: gives the system drawing library a copy of the destination on GPUs that cannot read the framebuffer
// from a fragment shader.
//
// The library's shaders have two ways to read what is already drawn: a framebuffer read, or two textures named
// "dest_tex" (colour target 0) and "coverage_tex" (colour target 1). Its host code only ever sets up the first.
// This file clears the framebuffer-read flag in the state the library gives each shader, so the shaders use the
// textures, and binds them: before each draw whose pipeline reads one, the pass is ended, the target is copied,
// and the pass is reopened with its contents loaded and every piece of encoder state put back.
//
// It also corrects the library's shaders for the older AMD shader compiler, which reads the wrong memory when a
// table is indexed with a signed 16-bit index of 128 or more (the gradient colour tables have 257 entries). The
// library's shader file is given to Metal from memory with those indexes made unsigned; rbfix_table.h (made by
// mkfix.py) lists the bytes for each known build of the file. On a build it does not know, the helper leaves the
// library to draw on the processor.
//
// Loaded by the GPU driver's companion library into every program except the window server. Only calls made by
// the drawing library itself are changed; every other Metal user passes straight through.
// RBDEST_LOG=1 prints one line per split and per unknown state call.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#import <objc/message.h>
#import <mach-o/dyld.h>
#import <mach-o/loader.h>
#import <CommonCrypto/CommonDigest.h>

#define NSLOT 31
#define NSAMP 16
static int g_log;
static FILE *g_out;                         // stderr, or the file named by RBDEST_LOG
static uintptr_t g_lo, g_hi;                 // the drawing library's code range (0 until it is loaded)
static BOOL from_library(uintptr_t ra) {
    if (!g_lo) {
        for (uint32_t i = 0; i < _dyld_image_count(); i++) {
            const char *nm = _dyld_get_image_name(i);
            if (!nm || !strstr(nm, "/RenderBox.framework/")) continue;
            const struct mach_header_64 *mh = (const void *)_dyld_get_image_header(i);
            const struct load_command *lc = (const void *)(mh + 1);
            for (uint32_t k = 0; k < mh->ncmds; k++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
                const struct segment_command_64 *sg = (const void *)lc;
                if (lc->cmd == LC_SEGMENT_64 && !strcmp(sg->segname, "__TEXT")) { g_hi = sg->vmaddr + _dyld_get_image_vmaddr_slide(i) + sg->vmsize; g_lo = g_hi - sg->vmsize; }
            }
        }
    }
    return g_lo && ra >= g_lo && ra < g_hi;
}
#define CALLER_IS_LIBRARY() from_library((uintptr_t)__builtin_return_address(0))
static const char K_INFO;                    // pipeline state -> NSNumber (dest index | coverage index << 8; 0xff = none)
static unsigned long g_splits, g_unsupported, g_each_draws;
static int g_each, g_clear;

static id (*real_rps)(id, SEL, id, NSUInteger, id *, NSError **);
static void (*real_rps_async)(id, SEL, id, NSUInteger, id);
static void (*real_rps_async0)(id, SEL, id, id);
static id (*real_enc)(id, SEL, id);

static const char K_SER;                     // pipeline state -> serial number, for the draw log
static unsigned g_ser; static int g_draws;
static const char *g_dump; static unsigned g_pass;   // RBDEST_DUMP=<dir>: every pass's colour targets as raw files
static void dump_target(id cb, id<MTLTexture> t, unsigned pass, int k) {
    if (!t) return;
    unsigned long f = t.pixelFormat, w = t.width, h = t.height;
    unsigned bpp = f == 10 ? 1 : f == 25 ? 2 : (f == 65 || f == 70 || f == 71 || f == 80 || f == 81 || f == 90) ? 4 : f == 115 ? 8 : 0;
    if (!bpp || t.sampleCount > 1) return;
    id<MTLBuffer> b = [[cb device] newBufferWithLength:w * h * bpp options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> e = [cb blitCommandEncoder];
    [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1) toBuffer:b destinationOffset:0 destinationBytesPerRow:w * bpp destinationBytesPerImage:w * h * bpp];
    [e endEncoding];
    char path[512]; snprintf(path, sizeof path, "%s/%04u_c%d_f%lu_%lux%lu.raw", g_dump, pass, k, f, w, h);
    NSString *ps = [NSString stringWithUTF8String:path];
    [cb addCompletedHandler:^(id<MTLCommandBuffer> c) { [[NSData dataWithBytesNoCopy:b.contents length:b.length freeWhenDone:NO] writeToFile:ps atomically:NO]; [b release]; }];
}
// One line per pipeline: its functions, and per colour target the format, blending and write mask.
static void describe(id ps, MTLRenderPipelineDescriptor *d, NSError **err) {
    if (!g_log) return;
    if (!ps) { fprintf(g_out, "rbdest: PIPELINE FAILED %s: %s\n", d.fragmentFunction.name.UTF8String, err && *err ? [[*err localizedDescription] UTF8String] : "?"); return; }
    unsigned n = ++g_ser; objc_setAssociatedObject(ps, &K_SER, @(n), OBJC_ASSOCIATION_RETAIN);
    fprintf(g_out, "rbdest: P%u %s / %s samples %lu a2c %d ds %lu/%lu", n, d.vertexFunction.name.UTF8String, d.fragmentFunction.name.UTF8String, (unsigned long)d.rasterSampleCount, d.alphaToCoverageEnabled, (unsigned long)d.depthAttachmentPixelFormat, (unsigned long)d.stencilAttachmentPixelFormat);
    for (int i = 0; i < 4; i++) { MTLRenderPipelineColorAttachmentDescriptor *a = d.colorAttachments[i]; if (!a.pixelFormat) continue;
        fprintf(g_out, " | c%d fmt %lu mask %lx blend %d rgb %lu(%lu,%lu) a %lu(%lu,%lu)", i, (unsigned long)a.pixelFormat, (unsigned long)a.writeMask, a.blendingEnabled, (unsigned long)a.rgbBlendOperation, (unsigned long)a.sourceRGBBlendFactor, (unsigned long)a.destinationRGBBlendFactor, (unsigned long)a.alphaBlendOperation, (unsigned long)a.sourceAlphaBlendFactor, (unsigned long)a.destinationAlphaBlendFactor); }
    fprintf(g_out, "\n");
}
static void note_pipeline(id ps, MTLRenderPipelineReflection *r) {
    if (!ps || !r) return;
    unsigned dest = 0xff, cov = 0xff;
    if (g_log) { fprintf(g_out, "rbdest: args P%u:", g_ser);
        for (MTLArgument *x in r.fragmentArguments) fprintf(g_out, " %s%s@%lu%s", x.type == MTLArgumentTypeTexture ? "T:" : x.type == MTLArgumentTypeBuffer ? "B:" : "S:", x.name.UTF8String, (unsigned long)x.index, x.active ? "" : "(off)");
        fprintf(g_out, " | vertex:"); for (MTLArgument *x in r.vertexArguments) fprintf(g_out, " %s@%lu", x.name.UTF8String, (unsigned long)x.index);
        fprintf(g_out, "\n"); }
    for (MTLArgument *a in r.fragmentArguments) {
        if (a.type != MTLArgumentTypeTexture || !a.active) continue;
        if ([a.name isEqualToString:@"dest_tex"]) dest = (unsigned)a.index;
        else if ([a.name isEqualToString:@"coverage_tex"]) cov = (unsigned)a.index;
    }
    if (dest == 0xff && cov == 0xff) return;
    objc_setAssociatedObject(ps, &K_INFO, @(dest | cov << 8), OBJC_ASSOCIATION_RETAIN);
}
static id fake_rps(id self, SEL c, id d, NSUInteger opts, id *refl, NSError **err) {
    if (!CALLER_IS_LIBRARY()) return real_rps(self, c, d, opts, refl, err);
    MTLRenderPipelineReflection *r = nil;
    id ps = real_rps(self, c, d, opts | MTLPipelineOptionArgumentInfo, &r, err);
    if (refl) *refl = r;
    describe(ps, d, err);
    note_pipeline(ps, r);
    if (g_log) fprintf(g_out, "rbdest: pipeline (options call) %s\n", objc_getAssociatedObject(ps, &K_INFO) ? "reads the target" : "-");
    return ps;
}
static id (*real_rps0)(id, SEL, id, NSError **);
static id fake_rps0(id self, SEL c, id d, NSError **err) {
    if (!CALLER_IS_LIBRARY()) return real_rps0(self, c, d, err);
    MTLRenderPipelineReflection *r = nil;
    id ps = real_rps(self, @selector(newRenderPipelineStateWithDescriptor:options:reflection:error:), d, MTLPipelineOptionArgumentInfo, &r, err);
    describe(ps, d, err);
    note_pipeline(ps, r);
    if (g_log) fprintf(g_out, "rbdest: pipeline (plain call) %s\n", objc_getAssociatedObject(ps, &K_INFO) ? "reads the target" : "-");
    return ps;
}
static void fake_rps_async(id self, SEL c, id d, NSUInteger opts, id handler) {
    if (!CALLER_IS_LIBRARY()) { real_rps_async(self, c, d, opts, handler); return; }
    void (^h)(id, id, NSError *) = [handler copy];
    real_rps_async(self, c, d, opts | MTLPipelineOptionArgumentInfo, ^(id ps, MTLRenderPipelineReflection *r, NSError *e) {
        note_pipeline(ps, r); if (g_log) fprintf(g_out, "rbdest: pipeline (async call) %s\n", ps && objc_getAssociatedObject(ps, &K_INFO) ? "reads the target" : "-"); h(ps, r, e); [h release];
    });
}
static void fake_rps_async0(id self, SEL c, id d, id handler) {
    if (!CALLER_IS_LIBRARY()) { real_rps_async0(self, c, d, handler); return; }
    void (^h)(id, NSError *) = [handler copy];
    real_rps_async(self, @selector(newRenderPipelineStateWithDescriptor:options:completionHandler:), d, MTLPipelineOptionArgumentInfo,
                   ^(id ps, MTLRenderPipelineReflection *r, NSError *e) { note_pipeline(ps, r); h(ps, e); [h release]; });
}

@interface RBDEnc : NSObject {
@public
    unsigned pass;
    id real, cb; MTLRenderPassDescriptor *desc;
    id pipe; unsigned info;
    struct { id b; NSUInteger o; NSData *bytes; } vb[NSLOT], fb[NSLOT];
    id vt[NSLOT], ft[NSLOT], vs[NSAMP], fs[NSAMP];
    id dss; uint32_t sref_f, sref_b; BOOL has_sref, has_vp, has_sc, has_cull, has_ff, has_fill, has_blend, has_bias, has_clip;
    MTLViewport vp; MTLScissorRect sc; MTLCullMode cull; MTLWinding ff; MTLTriangleFillMode fill;
    float blend[4], bias[3]; MTLDepthClipMode clip;
    id tmp[2];
}
@end

#define REAL(T, ...) ((T)objc_msgSend)(real, _cmd, ##__VA_ARGS__)
#define KEEP(slot, v) do { id n_ = [(id)(v) retain]; [slot release]; slot = n_; } while (0)

@implementation RBDEnc
- (void)dealloc {
    [real release]; [desc release]; [pipe release]; [dss release]; [tmp[0] release]; [tmp[1] release];
    for (int i = 0; i < NSLOT; i++) { [vb[i].b release]; [vb[i].bytes release]; [fb[i].b release]; [fb[i].bytes release]; [vt[i] release]; [ft[i] release]; }
    for (int i = 0; i < NSAMP; i++) { [vs[i] release]; [fs[i] release]; }
    [super dealloc];
}
// Anything not recorded below goes straight to the real encoder. A state call arriving here would be lost on a
// split, so it is reported.
- (id)forwardingTargetForSelector:(SEL)s {
    if (g_log) { const char *n = sel_getName(s); if (!strncmp(n, "set", 3) || !strncmp(n, "draw", 4)) fprintf(g_out, "rbdest: not recorded: %s\n", n); }
    return real;
}
- (BOOL)respondsToSelector:(SEL)s { return [super respondsToSelector:s] || [real respondsToSelector:s]; }
- (BOOL)conformsToProtocol:(Protocol *)p { return [real conformsToProtocol:p]; }
- (BOOL)isKindOfClass:(Class)c { return [super isKindOfClass:c] || [real isKindOfClass:c]; }
- (id<MTLDevice>)device { return [cb device]; }
- (NSString *)label { return [real label]; }
- (void)setLabel:(NSString *)l { [real setLabel:l]; }
- (void)endEncoding { [real endEncoding]; if (g_dump) { dump_target(cb, desc.colorAttachments[0].texture, pass, 0); dump_target(cb, desc.colorAttachments[1].texture, pass, 1); } }

- (void)setRenderPipelineState:(id)p { KEEP(pipe, p); NSNumber *n = objc_getAssociatedObject(p, &K_INFO); info = n ? n.unsignedIntValue : 0xffff; REAL(void (*)(id, SEL, id), p); }
- (void)setVertexBuffer:(id)b offset:(NSUInteger)o atIndex:(NSUInteger)i { if (i < NSLOT) { KEEP(vb[i].b, b); vb[i].o = o; KEEP(vb[i].bytes, nil); } REAL(void (*)(id, SEL, id, NSUInteger, NSUInteger), b, o, i); }
- (void)setVertexBufferOffset:(NSUInteger)o atIndex:(NSUInteger)i { if (i < NSLOT) vb[i].o = o; REAL(void (*)(id, SEL, NSUInteger, NSUInteger), o, i); }
- (void)setVertexBytes:(const void *)p length:(NSUInteger)l atIndex:(NSUInteger)i { if (i < NSLOT) { KEEP(vb[i].b, nil); NSData *d = [[NSData alloc] initWithBytes:p length:l]; [vb[i].bytes release]; vb[i].bytes = d; } REAL(void (*)(id, SEL, const void *, NSUInteger, NSUInteger), p, l, i); }
- (void)setFragmentBuffer:(id)b offset:(NSUInteger)o atIndex:(NSUInteger)i { if (i < NSLOT) { KEEP(fb[i].b, b); fb[i].o = o; KEEP(fb[i].bytes, nil); } REAL(void (*)(id, SEL, id, NSUInteger, NSUInteger), b, o, i); }
- (void)setFragmentBufferOffset:(NSUInteger)o atIndex:(NSUInteger)i { if (i < NSLOT) fb[i].o = o; REAL(void (*)(id, SEL, NSUInteger, NSUInteger), o, i); }
- (void)setFragmentBytes:(const void *)p length:(NSUInteger)l atIndex:(NSUInteger)i { if (i < NSLOT) { KEEP(fb[i].b, nil); NSData *d = [[NSData alloc] initWithBytes:p length:l]; [fb[i].bytes release]; fb[i].bytes = d; } REAL(void (*)(id, SEL, const void *, NSUInteger, NSUInteger), p, l, i); }
- (void)setVertexTexture:(id)t atIndex:(NSUInteger)i { if (i < NSLOT) KEEP(vt[i], t); REAL(void (*)(id, SEL, id, NSUInteger), t, i); }
- (void)setFragmentTexture:(id)t atIndex:(NSUInteger)i { if (i < NSLOT) KEEP(ft[i], t); REAL(void (*)(id, SEL, id, NSUInteger), t, i); }
- (void)setVertexSamplerState:(id)s atIndex:(NSUInteger)i { if (i < NSAMP) KEEP(vs[i], s); REAL(void (*)(id, SEL, id, NSUInteger), s, i); }
- (void)setFragmentSamplerState:(id)s atIndex:(NSUInteger)i { if (i < NSAMP) KEEP(fs[i], s); REAL(void (*)(id, SEL, id, NSUInteger), s, i); }
- (void)setDepthStencilState:(id)s { KEEP(dss, s); REAL(void (*)(id, SEL, id), s); }
- (void)setStencilReferenceValue:(uint32_t)v { sref_f = sref_b = v; has_sref = YES; REAL(void (*)(id, SEL, uint32_t), v); }
- (void)setStencilFrontReferenceValue:(uint32_t)f backReferenceValue:(uint32_t)b { sref_f = f; sref_b = b; has_sref = YES; REAL(void (*)(id, SEL, uint32_t, uint32_t), f, b); }
- (void)setViewport:(MTLViewport)v { vp = v; has_vp = YES; [(id<MTLRenderCommandEncoder>)real setViewport:v]; }
- (void)setScissorRect:(MTLScissorRect)r { sc = r; has_sc = YES; [(id<MTLRenderCommandEncoder>)real setScissorRect:r]; }
- (void)setCullMode:(MTLCullMode)m { cull = m; has_cull = YES; REAL(void (*)(id, SEL, MTLCullMode), m); }
- (void)setFrontFacingWinding:(MTLWinding)w { ff = w; has_ff = YES; REAL(void (*)(id, SEL, MTLWinding), w); }
- (void)setTriangleFillMode:(MTLTriangleFillMode)m { fill = m; has_fill = YES; REAL(void (*)(id, SEL, MTLTriangleFillMode), m); }
- (void)setDepthClipMode:(MTLDepthClipMode)m { clip = m; has_clip = YES; REAL(void (*)(id, SEL, MTLDepthClipMode), m); }
- (void)setBlendColorRed:(float)r green:(float)g blue:(float)b alpha:(float)a { blend[0] = r; blend[1] = g; blend[2] = b; blend[3] = a; has_blend = YES; [(id<MTLRenderCommandEncoder>)real setBlendColorRed:r green:g blue:b alpha:a]; }
- (void)setDepthBias:(float)d slopeScale:(float)s clamp:(float)c { bias[0] = d; bias[1] = s; bias[2] = c; has_bias = YES; [(id<MTLRenderCommandEncoder>)real setDepthBias:d slopeScale:s clamp:c]; }

// One copy of a colour target, as a texture the shader can read at the same pixel positions.
- (id)copyOf:(MTLRenderPassColorAttachmentDescriptor *)a into:(int)k {
    id<MTLTexture> t = a.texture;
    if (!t || t.sampleCount > 1) return nil;
    NSUInteger w = MAX(t.width >> a.level, 1), h = MAX(t.height >> a.level, 1);
    id<MTLTexture> d = tmp[k];
    if (!d || d.width != w || d.height != h || d.pixelFormat != t.pixelFormat) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:t.pixelFormat width:w height:h mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
        d = [[cb device] newTextureWithDescriptor:td];
        [tmp[k] release]; tmp[k] = d;
        if (!d) return nil;
    }
    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
    [bl copyFromTexture:t sourceSlice:a.slice sourceLevel:a.level sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
              toTexture:d destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [bl endEncoding];
    return d;
}
- (void)split {
    unsigned di = info & 0xff, ci = info >> 8 & 0xff;
    MTLRenderPassColorAttachmentDescriptor *a0 = desc.colorAttachments[0], *a1 = desc.colorAttachments[1];
    if ((di != 0xff && (!a0.texture || a0.texture.sampleCount > 1)) || (ci != 0xff && (!a1.texture || a1.texture.sampleCount > 1))) {
        if (!g_unsupported++ || g_log) fprintf(g_out, "rbdest: pass not split (multisampled or missing target)\n");
        return;
    }
    [real endEncoding]; [real release]; real = nil;
    id d0 = di != 0xff ? [self copyOf:a0 into:0] : nil, d1 = ci != 0xff ? [self copyOf:a1 into:1] : nil;
    if (g_dump) { dump_target(cb, a0.texture, 100001 + (unsigned)g_splits, 0); dump_target(cb, a1.texture, 100001 + (unsigned)g_splits, 1); }
    id<MTLRenderCommandEncoder> e = real = [real_enc(cb, @selector(renderCommandEncoderWithDescriptor:), desc) retain];
    if (pipe) [e setRenderPipelineState:pipe];
    for (NSUInteger i = 0; i < NSLOT; i++) {
        if (vb[i].b) [e setVertexBuffer:vb[i].b offset:vb[i].o atIndex:i]; else if (vb[i].bytes) [e setVertexBytes:vb[i].bytes.bytes length:vb[i].bytes.length atIndex:i];
        if (fb[i].b) [e setFragmentBuffer:fb[i].b offset:fb[i].o atIndex:i]; else if (fb[i].bytes) [e setFragmentBytes:fb[i].bytes.bytes length:fb[i].bytes.length atIndex:i];
        if (vt[i]) [e setVertexTexture:vt[i] atIndex:i];
        if (ft[i]) [e setFragmentTexture:ft[i] atIndex:i];
    }
    for (NSUInteger i = 0; i < NSAMP; i++) { if (vs[i]) [e setVertexSamplerState:vs[i] atIndex:i]; if (fs[i]) [e setFragmentSamplerState:fs[i] atIndex:i]; }
    if (dss) [e setDepthStencilState:dss];
    if (has_sref) [e setStencilFrontReferenceValue:sref_f backReferenceValue:sref_b];
    if (has_vp) [e setViewport:vp];
    if (has_sc) [e setScissorRect:sc];
    if (has_cull) [e setCullMode:cull];
    if (has_ff) [e setFrontFacingWinding:ff];
    if (has_fill) [e setTriangleFillMode:fill];
    if (has_clip) [e setDepthClipMode:clip];
    if (has_blend) [e setBlendColorRed:blend[0] green:blend[1] blue:blend[2] alpha:blend[3]];
    if (has_bias) [e setDepthBias:bias[0] slopeScale:bias[1] clamp:bias[2]];
    if (d0) [e setFragmentTexture:d0 atIndex:di];
    if (d1) [e setFragmentTexture:d1 atIndex:ci];
    g_splits++;
    if (g_log) fprintf(g_out, "rbdest: split %lu (dest %u coverage %u) target %lux%lu fmt %lu level %lu slice %lu type %lu\n", g_splits, di, ci,
                       (unsigned long)a0.texture.width, (unsigned long)a0.texture.height, (unsigned long)a0.texture.pixelFormat, (unsigned long)a0.level, (unsigned long)a0.slice, (unsigned long)a0.texture.textureType);
}
- (void)logDraw {
    fprintf(g_out, "rbdest: draw pass %u P%u%s tex", pass, [objc_getAssociatedObject(pipe, &K_SER) unsignedIntValue], info != 0xffff ? " (reads target)" : "");
    for (int i = 0; i < NSLOT; i++) if (ft[i]) fprintf(g_out, " %d:%p/%lu/%lux%lu", i, ft[i], (unsigned long)[ft[i] pixelFormat], (unsigned long)[ft[i] width], (unsigned long)[ft[i] height]);
    if (has_sc) fprintf(g_out, " sc %lu,%lu %lux%lu", (unsigned long)sc.x, (unsigned long)sc.y, (unsigned long)sc.width, (unsigned long)sc.height);
    fprintf(g_out, "\n");
    if (g_draws > 1) for (int i = 0; i < 6; i++) {
        const unsigned char *q = NULL; unsigned long len = 0;
        if (fb[i].b) { id<MTLBuffer> b = fb[i].b; fprintf(g_out, "rbdest:   fbuf %d buffer %p len %lu mode %lu off %lu:", i, b, (unsigned long)b.length, (unsigned long)b.storageMode, (unsigned long)fb[i].o); if (b.contents) { q = (const unsigned char *)b.contents + fb[i].o; len = b.length - fb[i].o; } }
        else if (fb[i].bytes) { fprintf(g_out, "rbdest:   fbuf %d bytes len %lu:", i, (unsigned long)fb[i].bytes.length); q = fb[i].bytes.bytes; len = fb[i].bytes.length; }
        else continue;
        for (unsigned long k = 0; q && k < len && k < 192; k++) fprintf(g_out, "%s%02x", k % 4 ? "" : " ", q[k]);
        if (g_dump && q && (i == 3 || i == 0)) { static unsigned nb; char path[512]; snprintf(path, sizeof path, "%s/buf_%04u_%u_i%d.bin", g_dump, pass, ++nb, i); FILE *f = fopen(path, "wb"); if (f) { fwrite(q, 1, len < 16384 ? len : 16384, f); fclose(f); } fprintf(g_out, " -> buf %u", nb); }
        fprintf(g_out, "\n");
    }
}
#define PRE() do { if (g_draws) [self logDraw]; if (info != 0xffff) [self split]; } while (0)
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n { PRE(); REAL(void (*)(id, SEL, MTLPrimitiveType, NSUInteger, NSUInteger), t, s, n); }
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n instanceCount:(NSUInteger)ic { PRE(); REAL(void (*)(id, SEL, MTLPrimitiveType, NSUInteger, NSUInteger, NSUInteger), t, s, n, ic); }
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n instanceCount:(NSUInteger)ic baseInstance:(NSUInteger)bi { PRE(); REAL(void (*)(id, SEL, MTLPrimitiveType, NSUInteger, NSUInteger, NSUInteger, NSUInteger), t, s, n, ic, bi); }
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)n indexType:(MTLIndexType)it indexBuffer:(id)b indexBufferOffset:(NSUInteger)o { PRE(); REAL(void (*)(id, SEL, MTLPrimitiveType, NSUInteger, MTLIndexType, id, NSUInteger), t, n, it, b, o); }
// A framebuffer read sees what earlier primitives of the SAME draw wrote; a copy taken before the draw does not.
// With g_each set, a draw that reads the target is issued one primitive at a time, with a fresh copy before each.
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)n indexType:(MTLIndexType)it indexBuffer:(id)b indexBufferOffset:(NSUInteger)o instanceCount:(NSUInteger)ic {
    if (info != 0xffff && g_each && (ic > 1 || (t == MTLPrimitiveTypeTriangle && n > 3))) {
        NSUInteger isz = it == MTLIndexTypeUInt16 ? 2 : 4, step = t == MTLPrimitiveTypeTriangle ? 3 : n;
        for (NSUInteger k = 0; k < ic; k++)
            for (NSUInteger i = 0; i + step <= n; i += step) {
                [self split];
                [(id<MTLRenderCommandEncoder>)real drawIndexedPrimitives:t indexCount:step indexType:it indexBuffer:b indexBufferOffset:o + i * isz instanceCount:1 baseVertex:0 baseInstance:k];
                g_each_draws++;
            }
        return;
    }
    PRE(); REAL(void (*)(id, SEL, MTLPrimitiveType, NSUInteger, MTLIndexType, id, NSUInteger, NSUInteger), t, n, it, b, o, ic);
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)n indexType:(MTLIndexType)it indexBuffer:(id)b indexBufferOffset:(NSUInteger)o instanceCount:(NSUInteger)ic baseVertex:(NSInteger)bv baseInstance:(NSUInteger)bi { PRE(); REAL(void (*)(id, SEL, MTLPrimitiveType, NSUInteger, MTLIndexType, id, NSUInteger, NSUInteger, NSInteger, NSUInteger), t, n, it, b, o, ic, bv, bi); }
@end

// A pass opened by the drawing library gets the recording encoder. Its own copy of the descriptor keeps what was
// drawn (store) and, for the passes reopened after a copy, starts from it (load).
static id fake_enc(id self, SEL c, MTLRenderPassDescriptor *d) {
    if (!d || !CALLER_IS_LIBRARY()) return real_enc(self, c, d);
    MTLRenderPassDescriptor *first = [d copy], *later = [d copy];
    for (int i = 0; i < 8; i++) {
        if (!first.colorAttachments[i].texture) continue;
        if (g_log) fprintf(g_out, "rbdest: target %d load %lu store %lu\n", i, (unsigned long)first.colorAttachments[i].loadAction, (unsigned long)first.colorAttachments[i].storeAction);
        if (g_clear && first.colorAttachments[i].loadAction == MTLLoadActionDontCare) { first.colorAttachments[i].loadAction = MTLLoadActionClear; first.colorAttachments[i].clearColor = MTLClearColorMake(0, 0, 0, 0); }
        if (first.colorAttachments[i].storeAction == MTLStoreActionDontCare) first.colorAttachments[i].storeAction = later.colorAttachments[i].storeAction = MTLStoreActionStore;
        later.colorAttachments[i].loadAction = MTLLoadActionLoad;
    }
    if (first.depthAttachment.texture) { if (first.depthAttachment.storeAction == MTLStoreActionDontCare) first.depthAttachment.storeAction = later.depthAttachment.storeAction = MTLStoreActionStore; later.depthAttachment.loadAction = MTLLoadActionLoad; }
    if (first.stencilAttachment.texture) { if (first.stencilAttachment.storeAction == MTLStoreActionDontCare) first.stencilAttachment.storeAction = later.stencilAttachment.storeAction = MTLStoreActionStore; later.stencilAttachment.loadAction = MTLLoadActionLoad; }
    id e = real_enc(self, c, first);
    [first release];
    if (!e) { [later release]; return nil; }
    if (g_log) fprintf(g_out, "rbdest: pass targets %p %p ds %p/%p\n", d.colorAttachments[0].texture, d.colorAttachments[1].texture, d.depthAttachment.texture, d.stencilAttachment.texture);
    if (g_log) fprintf(g_out, "rbdest: pass c0 %lux%lu fmt %lu samples %lu resolve %d c1 %d depth %d stencil %d\n", (unsigned long)d.colorAttachments[0].texture.width, (unsigned long)d.colorAttachments[0].texture.height,
                       (unsigned long)d.colorAttachments[0].texture.pixelFormat, (unsigned long)d.colorAttachments[0].texture.sampleCount, d.colorAttachments[0].resolveTexture != nil, d.colorAttachments[1].texture != nil, d.depthAttachment.texture != nil, d.stencilAttachment.texture != nil);
    RBDEnc *p = [[RBDEnc alloc] init];
    p->real = [e retain]; p->cb = self; p->desc = later; p->info = 0xffff; p->pass = ++g_pass;
    return [p autorelease];
}

static void *swap(Class cls, SEL s, void *fn) {
    Method m = class_getInstanceMethod(cls, s);
    if (!m) return NULL;
    void *old = (void *)method_getImplementation(m);
    if (!class_addMethod(cls, s, (IMP)fn, method_getTypeEncoding(m))) method_setImplementation(m, (IMP)fn);
    return old;
}
// ---- the corrected shader file ----
static void install_driver(void);
struct rbfix_byte { unsigned off; unsigned char was, now; };
struct rbfix_hash { unsigned field, start, size; };       // a shader's hash field and the bytes it covers
static const struct rbfix { unsigned char sha[32]; unsigned nbytes; const struct rbfix_byte *bytes; unsigned nhash; const struct rbfix_hash *hash; } g_fixes[] = {
#include "rbfix_table.h"
};
#define SHADER_FILE "/System/Library/PrivateFrameworks/RenderBox.framework/Versions/A/Resources/default.metallib"
static NSData *g_shaders_was, *g_shaders;                  // the file as it is on disk, and corrected
static int g_shaders_state;                                // 0 not read yet, 1 ready, 2 unusable

static BOOL read_shaders(void) {
    NSData *d = [NSData dataWithContentsOfFile:@SHADER_FILE];
    if (!d) { fprintf(g_out, "rbdest: the shader file could not be read\n"); return NO; }
    unsigned char sha[32]; CC_SHA256(d.bytes, (CC_LONG)d.length, sha);
    for (size_t i = 0; i < sizeof g_fixes / sizeof g_fixes[0]; i++) {
        const struct rbfix *f = &g_fixes[i];
        if (memcmp(f->sha, sha, 32)) continue;
        NSMutableData *m = [d mutableCopy]; unsigned char *b = m.mutableBytes;
        for (unsigned k = 0; k < f->nbytes; k++) {
            if (f->bytes[k].off >= m.length || b[f->bytes[k].off] != f->bytes[k].was) { fprintf(g_out, "rbdest: the shader file does not match its table\n"); [m release]; return NO; }
            b[f->bytes[k].off] = f->bytes[k].now;
        }
        for (unsigned k = 0; k < f->nhash; k++) {
            if ((size_t)f->hash[k].start + f->hash[k].size > m.length || (size_t)f->hash[k].field + 32 > m.length) { [m release]; return NO; }
            CC_SHA256(b + f->hash[k].start, f->hash[k].size, b + f->hash[k].field);
        }
        g_shaders_was = [d retain]; g_shaders = m;
        return YES;
    }
    fprintf(g_out, "rbdest: this build of the shader file is not known\n");
    return NO;
}
static BOOL load_shaders(void) {
    @synchronized ([NSData class]) { if (!g_shaders_state) g_shaders_state = read_shaders() ? 1 : 2; }
    return g_shaders_state == 1;
}
static id corrected_library(id dev, NSError **err) {
    dispatch_data_t dd = dispatch_data_create(g_shaders.bytes, g_shaders.length, NULL, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id lib = ((id (*)(id, SEL, dispatch_data_t, NSError **))objc_msgSend)(dev, @selector(newLibraryWithData:error:), dd, err);
    dispatch_release(dd);
    if (g_log) fprintf(g_out, "rbdest: shader file given from memory, corrected (%s)\n", lib ? "ok" : "refused");
    return lib;
}
static BOOL is_shader_file(id dev, NSString *path) {
    install_driver();
    Class dc = objc_getClass("BronzeMtlDevice");
    return path && dc && [dev isKindOfClass:dc] && [path hasSuffix:@"default.metallib"] && load_shaders() && [[path stringByResolvingSymlinksInPath] isEqualToString:[@SHADER_FILE stringByResolvingSymlinksInPath]]; }
static id (*real_lib_url)(id, SEL, NSURL *, NSError **);
static id fake_lib_url(id self, SEL c, NSURL *u, NSError **err) { return is_shader_file(self, u.path) ? corrected_library(self, err) : real_lib_url(self, c, u, err); }
static id (*real_lib_file)(id, SEL, NSString *, NSError **);
static id fake_lib_file(id self, SEL c, NSString *f, NSError **err) { return is_shader_file(self, f) ? corrected_library(self, err) : real_lib_file(self, c, f, err); }
static id (*real_lib_bundle)(id, SEL, NSBundle *, NSError **);
static id fake_lib_bundle(id self, SEL c, NSBundle *b, NSError **err) { return is_shader_file(self, [b pathForResource:@"default" ofType:@"metallib"]) ? corrected_library(self, err) : real_lib_bundle(self, c, b, err); }
static id (*real_lib_data)(id, SEL, dispatch_data_t, NSError **);
static id fake_lib_data(id self, SEL c, dispatch_data_t d, NSError **err) {
    if (d && g_shaders_state == 1 && dispatch_data_get_size(d) == g_shaders_was.length) {
        const void *p = NULL; size_t n = 0; dispatch_data_t flat = dispatch_data_create_map(d, &p, &n);
        BOOL same = n == g_shaders_was.length && !memcmp(p, g_shaders_was.bytes, n);
        dispatch_release(flat);
        if (same) { dispatch_data_t dd = dispatch_data_create(g_shaders.bytes, g_shaders.length, NULL, DISPATCH_DATA_DESTRUCTOR_DEFAULT); id lib = real_lib_data(self, c, dd, err); dispatch_release(dd);
            if (g_log) fprintf(g_out, "rbdest: shader data replaced with the corrected copy (%s)\n", lib ? "ok" : "refused"); return lib; }
    }
    return real_lib_data(self, c, d, err);
}

// The library gives each shader its state as four 32-bit words (function constant 0). Bit 15 of the third word
// says "read the framebuffer"; without it the shader reads the two textures this file binds.
static void (*real_cv_idx)(id, SEL, const void *, MTLDataType, NSUInteger);
static void fake_cv_idx(id self, SEL c, const void *v, MTLDataType t, NSUInteger i) {
    if (v && t == MTLDataTypeUInt4 && i == 0 && CALLER_IS_LIBRARY()) {
        install_driver();
        unsigned w[4]; memcpy(w, v, sizeof w); w[2] &= ~0x8000u;
        real_cv_idx(self, c, w, t, i); return;
    }
    real_cv_idx(self, c, v, t, i);
}

// The driver's own classes exist only once the driver is loaded, which can be after this file. The hooks on
// Metal's base classes below are placed at start; each of them calls this before doing its work, and the first
// call that finds the driver's classes places the rest. The library asks for its shader file and sets shader
// state before it makes any pipeline or pass, so nothing is missed.
static int g_state;                             // 0 waiting for the driver, 1 installed, 2 given up
static void install_driver(void) {
    if (g_state) return;
    Class dc = objc_getClass("BronzeMtlDevice"), cb = objc_getClass("BronzeMtlCmdBuffer");
    if (!dc || !cb) return;
    @synchronized ([NSObject class]) {
        if (g_state) return;
        real_rps = swap(dc, @selector(newRenderPipelineStateWithDescriptor:options:reflection:error:), fake_rps);
        real_rps_async = swap(dc, @selector(newRenderPipelineStateWithDescriptor:options:completionHandler:), fake_rps_async);
        real_rps_async0 = swap(dc, @selector(newRenderPipelineStateWithDescriptor:completionHandler:), fake_rps_async0);
        real_rps0 = swap(dc, @selector(newRenderPipelineStateWithDescriptor:error:), fake_rps0);
        real_enc = swap(cb, @selector(renderCommandEncoderWithDescriptor:), fake_enc);
        if (!real_rps || !real_rps0 || !real_rps_async || !real_rps_async0 || !real_enc) { g_state = 2; fprintf(g_out, "rbdest: a hook is missing\n"); }
        else { g_state = 1; if (g_log) fprintf(g_out, "rbdest: installed in %s\n", getprogname()); }
    }
}
static void on_image(const struct mach_header *mh, intptr_t slide) { install_driver(); }

// ---- ASTC textures on GPUs without ASTC ----
// Apple's GPUs read ASTC-compressed textures; the AMD GPUs do not, and Metal stops a program that asks for one
// ("MTLTextureDescriptor has invalid pixelFormat"). Such a texture is made as RGBA8 (sRGB for the sRGB formats) of
// the same size, and every upload into it from the processor or from a buffer is decoded block by block
// (astc_dec.h). Independent of the drawing-library work above: placed for every program, the drawing library on
// the GPU or not. A buffer upload from private memory cannot be read here and is left empty (logged once).
#include "astc_dec.h"
static const char K_ASTC;                    // texture -> NSNumber: block width | height << 8 | srgb << 16
static id (*real_tex_dev)(id, SEL, MTLTextureDescriptor *);
static id (*real_tex_heap)(id, SEL, MTLTextureDescriptor *);
static id (*real_tex_heap_off)(id, SEL, MTLTextureDescriptor *, NSUInteger);
static void (*real_replace)(id, SEL, MTLRegion, NSUInteger, const void *, NSUInteger);
static void (*real_replace_s)(id, SEL, MTLRegion, NSUInteger, NSUInteger, const void *, NSUInteger, NSUInteger);
static void (*real_blit_bt)(id, SEL, id, NSUInteger, NSUInteger, NSUInteger, MTLSize, id, NSUInteger, NSUInteger, MTLOrigin);
static void (*real_blit_bt_o)(id, SEL, id, NSUInteger, NSUInteger, NSUInteger, MTLSize, id, NSUInteger, NSUInteger, MTLOrigin, MTLBlitOption);
static unsigned long g_astc_tex, g_astc_up;

static MTLTextureDescriptor *astc_desc(MTLTextureDescriptor *d, unsigned *tag) {
    int bw, bh, srgb;
    if (!d || !astc_format((unsigned)d.pixelFormat, &bw, &bh, &srgb)) return nil;
    MTLTextureDescriptor *n = [[d copy] autorelease];
    n.pixelFormat = srgb ? MTLPixelFormatRGBA8Unorm_sRGB : MTLPixelFormatRGBA8Unorm;
    *tag = (unsigned)bw | (unsigned)bh << 8 | (unsigned)srgb << 16;
    return n;
}
static id astc_tag(id t, unsigned tag) {
    if (t) { objc_setAssociatedObject(t, &K_ASTC, @(tag), OBJC_ASSOCIATION_RETAIN_NONATOMIC); g_astc_tex++;
             if (g_log) fprintf(g_out, "rbdest: ASTC %ux%u texture %lux%lu as RGBA8\n", tag & 0xff, (tag >> 8) & 0xff, (unsigned long)[t width], (unsigned long)[t height]); }
    return t;
}
static id fake_tex_dev(id self, SEL c, MTLTextureDescriptor *d) {
    unsigned tag; MTLTextureDescriptor *n = astc_desc(d, &tag);
    return n ? astc_tag(real_tex_dev(self, c, n), tag) : real_tex_dev(self, c, d);
}
static id fake_tex_heap(id self, SEL c, MTLTextureDescriptor *d) {
    unsigned tag; MTLTextureDescriptor *n = astc_desc(d, &tag);
    return n ? astc_tag(real_tex_heap(self, c, n), tag) : real_tex_heap(self, c, d);
}
static id fake_tex_heap_off(id self, SEL c, MTLTextureDescriptor *d, NSUInteger off) {
    unsigned tag; MTLTextureDescriptor *n = astc_desc(d, &tag);
    return n ? astc_tag(real_tex_heap_off(self, c, n, off), tag) : real_tex_heap_off(self, c, d, off);
}
static unsigned astc_of(id t) { NSNumber *n = t ? objc_getAssociatedObject(t, &K_ASTC) : nil; return n ? n.unsignedIntValue : 0; }
/* w x h texels from rows of blocks (bpr bytes apart) into a new RGBA8 buffer, rows w*4 bytes apart */
static uint8_t *astc_unpack(unsigned tag, const uint8_t *src, NSUInteger bpr, NSUInteger w, NSUInteger h) {
    int bw = tag & 0xff, bh = (tag >> 8) & 0xff, srgb = (tag >> 16) & 1;
    NSUInteger nbx = (w + bw - 1) / bw, nby = (h + bh - 1) / bh;
    uint8_t *out = malloc(w * h * 4), tex[144 * 4];
    if (!out) return NULL;
    for (NSUInteger by = 0; by < nby; by++) for (NSUInteger bx = 0; bx < nbx; bx++) {
        astc_decode_block(src + by * bpr + bx * 16, bw, bh, srgb, tex);
        for (int y = 0; y < bh; y++) {
            NSUInteger py = by * bh + y; if (py >= h) break;
            NSUInteger px = bx * bw, n = (px + bw <= w) ? (NSUInteger)bw : w - px;
            memcpy(out + (py * w + px) * 4, tex + y * bw * 4, n * 4);
        }
    }
    g_astc_up++;
    return out;
}
static void fake_replace(id self, SEL c, MTLRegion r, NSUInteger lvl, const void *b, NSUInteger bpr) {
    unsigned tag = astc_of(self);
    if (!tag || !b) { real_replace(self, c, r, lvl, b, bpr); return; }
    uint8_t *o = astc_unpack(tag, b, bpr, r.size.width, r.size.height);
    if (o) { real_replace(self, c, r, lvl, o, r.size.width * 4); free(o); }
}
static void fake_replace_s(id self, SEL c, MTLRegion r, NSUInteger lvl, NSUInteger sl, const void *b, NSUInteger bpr, NSUInteger bpi) {
    unsigned tag = astc_of(self);
    if (!tag || !b) { real_replace_s(self, c, r, lvl, sl, b, bpr, bpi); return; }
    NSUInteger d = r.size.depth ? r.size.depth : 1, plane = r.size.width * r.size.height * 4;
    for (NSUInteger z = 0; z < d; z++) {
        uint8_t *o = astc_unpack(tag, (const uint8_t *)b + z * bpi, bpr, r.size.width, r.size.height);
        if (!o) return;
        MTLRegion r1 = r; r1.origin.z = r.origin.z + z; r1.size.depth = 1;
        real_replace_s(self, c, r1, lvl, sl, o, r.size.width * 4, plane);
        free(o);
    }
}
static id astc_buffer_copy(id buf, NSUInteger off, NSUInteger bpr, NSUInteger bpi, MTLSize sz, unsigned tag, id tex) {
    const uint8_t *src = [buf contents];
    if (!src) { static int once; if (!once++) fprintf(g_out, "rbdest: ASTC upload from a private buffer left empty\n"); return nil; }
    NSUInteger d = sz.depth ? sz.depth : 1, plane = sz.width * sz.height * 4;
    id nb = [[tex device] newBufferWithLength:plane * d options:MTLResourceStorageModeShared];
    if (!nb) return nil;
    for (NSUInteger z = 0; z < d; z++) {
        uint8_t *o = astc_unpack(tag, src + off + z * bpi, bpr, sz.width, sz.height);
        if (!o) { [nb release]; return nil; }
        memcpy((uint8_t *)[nb contents] + z * plane, o, plane); free(o);
    }
    return nb;
}
static void fake_blit_bt(id self, SEL c, id buf, NSUInteger off, NSUInteger bpr, NSUInteger bpi, MTLSize sz, id tex, NSUInteger sl, NSUInteger lvl, MTLOrigin org) {
    unsigned tag = astc_of(tex);
    if (!tag) { real_blit_bt(self, c, buf, off, bpr, bpi, sz, tex, sl, lvl, org); return; }
    id nb = astc_buffer_copy(buf, off, bpr, bpi, sz, tag, tex);
    if (!nb) return;
    real_blit_bt(self, c, nb, 0, sz.width * 4, sz.width * sz.height * 4, sz, tex, sl, lvl, org);
    [nb release];                               // the command buffer keeps it until the copy has run
}
static void fake_blit_bt_o(id self, SEL c, id buf, NSUInteger off, NSUInteger bpr, NSUInteger bpi, MTLSize sz, id tex, NSUInteger sl, NSUInteger lvl, MTLOrigin org, MTLBlitOption opt) {
    unsigned tag = astc_of(tex);
    if (!tag) { real_blit_bt_o(self, c, buf, off, bpr, bpi, sz, tex, sl, lvl, org, opt); return; }
    id nb = astc_buffer_copy(buf, off, bpr, bpi, sz, tag, tex);
    if (!nb) return;
    real_blit_bt_o(self, c, nb, 0, sz.width * 4, sz.width * sz.height * 4, sz, tex, sl, lvl, org, opt);
    [nb release];
}
static int g_astc_state;                     // 0 waiting for the driver, 1 placed, 2 a hook is missing
static void astc_install(void) {
    if (g_astc_state) return;
    Class dc = objc_getClass("BronzeMtlDevice"), tc = objc_getClass("BronzeMtlTexture"),
          hc = objc_getClass("BronzeMtlHeap"), bc = objc_getClass("BronzeMtlBlitCmdEncoder");
    if (!dc || !tc || !hc || !bc) return;
    @synchronized ([NSObject class]) {
        if (g_astc_state) return;
        real_tex_dev = swap(dc, @selector(newTextureWithDescriptor:), fake_tex_dev);
        real_tex_heap = swap(hc, @selector(newTextureWithDescriptor:), fake_tex_heap);
        real_tex_heap_off = swap(hc, @selector(newTextureWithDescriptor:atOffset:), fake_tex_heap_off);
        real_replace = swap(tc, @selector(replaceRegion:mipmapLevel:withBytes:bytesPerRow:), fake_replace);
        real_replace_s = swap(tc, @selector(replaceRegion:mipmapLevel:slice:withBytes:bytesPerRow:bytesPerImage:), fake_replace_s);
        real_blit_bt = swap(bc, @selector(copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:), fake_blit_bt);
        real_blit_bt_o = swap(bc, @selector(copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:options:), fake_blit_bt_o);
        g_astc_state = (real_tex_dev && real_tex_heap && real_tex_heap_off && real_replace && real_replace_s && real_blit_bt && real_blit_bt_o) ? 1 : 2;
        if (g_astc_state == 2) fprintf(g_out, "rbdest: an ASTC hook is missing\n");
        else if (g_log) fprintf(g_out, "rbdest: ASTC emulation placed in %s\n", getprogname());
    }
}
static void astc_on_image(const struct mach_header *mh, intptr_t slide) { astc_install(); }


// Loaded with the GPU driver (or before it). The window server composes the screen itself and is left alone; a
// program told to draw on the processor (RB_DISABLE_GPU=1) has no use for this.
__attribute__((constructor)) static void rbdest_init(void) {
    if (!strcmp(getprogname(), "WindowServer") || getenv("RBDEST_OFF")) return;
    {   const char *lg0 = getenv("RBDEST_LOG"); g_log = lg0 != NULL; g_out = stderr;
        if (lg0 && lg0[0] == '/') { FILE *f = fopen(lg0, "a"); if (f) { setvbuf(f, NULL, _IOLBF, 0); g_out = f; } }
        astc_install();
        if (!g_astc_state) _dyld_register_func_for_add_image(astc_on_image); }
    const char *off = getenv("RB_DISABLE_GPU");
    if (off && off[0] == '1') return;
    g_each = getenv("RBDEST_EACH") != NULL;
    g_clear = getenv("RBDEST_CLEAR") != NULL;
    g_draws = getenv("RBDEST_DRAWS") ? atoi(getenv("RBDEST_DRAWS")) : 0; g_dump = getenv("RBDEST_DUMP");
    Class base = objc_getClass("_MTLDevice"), cv = objc_getClass("MTLFunctionConstantValuesInternal");
    if (!base || !cv) { fprintf(g_out, "rbdest: not installed (Metal's classes are not the expected ones)\n"); return; }
    real_lib_data = swap(base, @selector(newLibraryWithData:error:), fake_lib_data);     // first: the others may end in it
    real_lib_url = swap(base, @selector(newLibraryWithURL:error:), fake_lib_url);
    real_lib_file = swap(base, @selector(newLibraryWithFile:error:), fake_lib_file);
    real_lib_bundle = swap(base, @selector(newDefaultLibraryWithBundle:error:), fake_lib_bundle);
    real_cv_idx = swap(cv, @selector(setConstantValue:type:atIndex:), fake_cv_idx);
    if (!real_lib_data || !real_lib_url || !real_cv_idx) fprintf(g_out, "rbdest: a base hook is missing\n");
    install_driver();
    if (!g_state) _dyld_register_func_for_add_image(on_image);
}
