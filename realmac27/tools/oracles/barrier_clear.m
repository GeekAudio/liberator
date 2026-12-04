// Cleared-but-undrawn read-back oracle. Pass: clear to C; draw red only in the left quarter; render-target barrier;
// draw the right half by copying from a quarter to the left, i.e. from pixels that were CLEARED and never drawn.
// The right half must equal C. Formats and clear colours vary; "split" ends the pass instead of the barrier.
#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
int main(int argc, char **argv) {
    @autoreleasepool {
        int iters = argc > 2 ? atoi(argv[2]) : 60;
        id<MTLDevice> dev = nil; for (id<MTLDevice> d in MTLCopyAllDevices()) if (!d.isHeadless) { dev = d; break; }
        if (!dev) dev = MTLCreateSystemDefaultDevice();
        NSError *e = nil;
        id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]] error:&e];
        struct { MTLPixelFormat f; const char *n; } fm[] = { { MTLPixelFormatBGRA8Unorm, "BGRA8" }, { MTLPixelFormatRGBA16Float, "RGBA16F" },
            { MTLPixelFormatBGR10A2Unorm, "BGR10A2" }, { MTLPixelFormatRGBA8Unorm, "RGBA8" }, { MTLPixelFormatBGRA8Unorm_sRGB, "BGRA8s" } };
        double cc[4][4] = { { 0, 0, 0, 0 }, { 0, 0, 0, 1 }, { 1, 1, 1, 1 }, { 0.5, 0.25, 0.75, 1 } };
        int W = 1024, H = 512;
        id<MTLCommandQueue> q = [dev newCommandQueue];
        for (int f = 0; f < 5; f++) for (int mode = 0; mode < 2; mode++) {
            MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
            pd.vertexFunction = [lib newFunctionWithName:@"vs"]; pd.colorAttachments[0].pixelFormat = fm[f].f;
            pd.fragmentFunction = [lib newFunctionWithName:@"fill"]; id<MTLRenderPipelineState> pfill = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
            pd.fragmentFunction = [lib newFunctionWithName:@"copyshift"]; id<MTLRenderPipelineState> pcopy = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
            if (!pfill || !pcopy) { printf("%s: pipeline refused\n", fm[f].n); break; }
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fm[f].f width:W height:H mipmapped:NO];
            td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
            id<MTLTexture> rt = [dev newTextureWithDescriptor:td];
            MTLTextureDescriptor *od = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:W height:H mipmapped:NO];
            od.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; od.storageMode = MTLStorageModeManaged;
            id<MTLBuffer> out = [dev newBufferWithLength:W * H * 16 options:MTLResourceStorageModeShared];
            for (int c = 0; c < 4; c++) {
                int bad = 0; float got[4] = { 0 };
                for (int it = 0; it < iters; it++) {
                    id<MTLCommandBuffer> cb = [q commandBuffer];
                    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor new];
                    rp.colorAttachments[0].texture = rt; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
                    rp.colorAttachments[0].clearColor = MTLClearColorMake(cc[c][0], cc[c][1], cc[c][2], cc[c][3]); rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                    id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
                    float lq[4] = { 0, 0, 0.25f, 1 }, rh[4] = { 0.5f, 0, 0.5f, 1 }, red[4] = { 1, 0, 0, 1 };
                    [en setRenderPipelineState:pfill]; [en setVertexBytes:lq length:16 atIndex:0]; [en setFragmentBytes:red length:16 atIndex:0];
                    [en drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
                    if (mode == 0) [en memoryBarrierWithScope:MTLBarrierScopeRenderTargets afterStages:MTLRenderStageFragment beforeStages:MTLRenderStageFragment];
                    else { [en endEncoding]; rp.colorAttachments[0].loadAction = MTLLoadActionLoad; en = [cb renderCommandEncoderWithDescriptor:rp]; }
                    [en setRenderPipelineState:pcopy]; [en setVertexBytes:rh length:16 atIndex:0]; [en setFragmentTexture:rt atIndex:0];
                    [en drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
                    [en endEncoding];
                    // convert to float for one reader for every format: draw rt into an RGBA32F texture is overkill; read raw via blit instead
                    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
                    NSUInteger bpp = fm[f].f == MTLPixelFormatRGBA16Float ? 8 : 4;
                    [bl copyFromTexture:rt sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, H, 1)
                               toBuffer:out destinationOffset:0 destinationBytesPerRow:W * bpp destinationBytesPerImage:W * H * bpp];
                    [bl endEncoding]; [cb commit]; [cb waitUntilCompleted];
                    // compare the right half against a pixel of the cleared, never-drawn band (x in 0.25..0.5): both must be the clear colour
                    const unsigned char *p = out.contents; int wrong = 0;
                    const unsigned char *ref = p + (100 * W + 300) * bpp;
                    for (int y = 8; y < H; y += 61) for (int x = W / 2 + 8; x < W; x += 37)
                        if (memcmp(p + (y * W + x) * bpp, ref, bpp)) { wrong++; }
                    bad += wrong > 0;
                }
                printf("%-8s %-7s clear(%.2g,%.2g,%.2g,%.2g): wrong frames %d of %d\n", fm[f].n, mode == 0 ? "barrier" : "split", cc[c][0], cc[c][1], cc[c][2], cc[c][3], bad, iters);
            }
        }
    }
    return 0;
}
