// Managed-buffer ring oracle. Each round: write this round's colour into a MANAGED buffer, announce the range, draw a
// quad whose fragment colour comes from that buffer, commit WITHOUT waiting, and at once overwrite the same bytes
// with a poison colour (announced too) - what a compositor does when it reuses a parameter ring for the next frame.
// The drawn pixel must be this round's colour. ring <metallib> <rounds> <mode>:
//   mode 0 = control, wait for completion before overwriting (must be 0 wrong)
//   mode 1 = overwrite right after commit
//   mode 2 = as 1, with the buffer bound at a growing offset (a ring that advances)
//   mode 7 = as 1, committed with commitAndWaitUntilSubmitted (the window server's way)
#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
#import <unistd.h>
#import <mach/mach_time.h>
int main(int argc, char **argv) {
    @autoreleasepool {
        int rounds = atoi(argv[2]), mode = atoi(argv[3]);
        id<MTLDevice> dev = nil; for (id<MTLDevice> d in MTLCopyAllDevices()) if (!d.isHeadless) { dev = d; break; }
        if (!dev) dev = MTLCreateSystemDefaultDevice();
        NSError *e = nil;
        id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]] error:&e];
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vs"]; pd.fragmentFunction = [lib newFunctionWithName:@"fill"];
        pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
        if (!ps) { printf("pipeline refused\n"); return 1; }
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:256 height:256 mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> rt = [dev newTextureWithDescriptor:td];
        id<MTLBuffer> ring = [dev newBufferWithLength:65536 options:MTLResourceStorageModeManaged];
        id<MTLBuffer> out = [dev newBufferWithLength:16 * 16 * 4 options:MTLResourceStorageModeShared];
        id<MTLCommandQueue> q = [dev newCommandQueue];
        int wrong = 0, poison = 0, other = 0; uint64_t t0 = mach_absolute_time();
        for (int i = 0; i < rounds; i++) {
            NSUInteger off = mode == 2 ? (NSUInteger)(i % 1024) * 16 : 0;
            float g = (40 + (i % 5) * 50) / 255.0f, col[4] = { 0, g, 0, 1 }, bad[4] = { 1, 0, 1, 1 };
            memcpy((char *)ring.contents + off, col, 16); [ring didModifyRange:NSMakeRange(off, 16)];
            id<MTLCommandBuffer> cb = [q commandBuffer];
            MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor new];
            rp.colorAttachments[0].texture = rt; rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 1, 1); rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
            float full[4] = { 0, 0, 1, 1 };
            [en setRenderPipelineState:ps]; [en setVertexBytes:full length:16 atIndex:0]; [en setFragmentBuffer:ring offset:off atIndex:0];
            [en drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4]; [en endEncoding];
            if (mode == 7) [(id)cb performSelector:NSSelectorFromString(@"commitAndWaitUntilSubmitted")]; else
            [cb commit];
            if (mode == 0) [cb waitUntilCompleted];
            if (mode == 3) [cb waitUntilScheduled];
            if (mode == 4) { id<MTLCommandBuffer> f = [q commandBuffer]; [f commit]; [f waitUntilScheduled]; }
            if (mode == 5) usleep(300);
            if (mode == 6) usleep(3000);
            memcpy((char *)ring.contents + off, bad, 16); [ring didModifyRange:NSMakeRange(off, 16)];
            id<MTLCommandBuffer> cb2 = [q commandBuffer]; id<MTLBlitCommandEncoder> bl = [cb2 blitCommandEncoder];
            [bl copyFromTexture:rt sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(100, 100, 0) sourceSize:MTLSizeMake(16, 16, 1)
                       toBuffer:out destinationOffset:0 destinationBytesPerRow:64 destinationBytesPerImage:1024];
            [bl endEncoding]; [cb2 commit]; [cb2 waitUntilCompleted];
            const unsigned char *p = out.contents; int want = 40 + (i % 5) * 50;      // BGRA: p[1] green, p[2] red
            if (abs(p[1] - want) > 2 || p[2] > 2) { wrong++; if (p[2] > 250 && p[0] > 250) poison++; else other++; }
        }
        printf("%.0f us per round; ", (mach_absolute_time() - t0) / 1000.0 / rounds);
        printf("mode %d: wrong %d of %d (poison colour %d, other %d)\n", mode, wrong, rounds, poison, other);
    }
    return 0;
}
