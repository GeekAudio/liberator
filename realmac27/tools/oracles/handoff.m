// Cross-process hand-off oracle. A producer process draws frame i into a shared surface (many overdrawn quads, the
// last one in the frame's colour), commits WITHOUT waiting and at once tells a consumer process, which copies the
// surface out on its own command queue and checks the colour. A stale or mixed read is counted.
// xp <metallib> <frames> <wait 0|1> : wait=1 makes the producer wait for completion first (the control: must be 0).
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <Foundation/Foundation.h>
#import <sys/socket.h>
#import <unistd.h>
static id<MTLDevice> pick(void) { for (id<MTLDevice> d in MTLCopyAllDevices()) if (!d.isHeadless) return d; return MTLCreateSystemDefaultDevice(); }
int main(int argc, char **argv) {
    int frames = atoi(argv[2]), wait = atoi(argv[3]), sv[2], W = 2048, H = 2048;
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    pid_t kid = fork();
    @autoreleasepool {
        if (kid == 0) {                                           // consumer
            unsigned sid; read(sv[1], &sid, 4);
            IOSurfaceRef s = IOSurfaceLookup(sid); if (!s) { int bad = -1; write(sv[1], &bad, 4); _exit(1); }
            id<MTLDevice> dev = pick(); id<MTLCommandQueue> q = [dev newCommandQueue];
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead;
            id<MTLTexture> t = [dev newTextureWithDescriptor:td iosurface:s plane:0];
            id<MTLBuffer> out = [dev newBufferWithLength:64 * 64 * 4 options:MTLResourceStorageModeShared];
            for (;;) {
                int i; if (read(sv[1], &i, 4) != 4 || i < 0) break;
                id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
                [bl copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(W - 64, H - 64, 0) sourceSize:MTLSizeMake(64, 64, 1)
                           toBuffer:out destinationOffset:0 destinationBytesPerRow:256 destinationBytesPerImage:64 * 64 * 4];
                [bl endEncoding]; [cb commit]; [cb waitUntilCompleted];
                const unsigned char *p = out.contents; int want = 40 + (i % 5) * 50, bad = 0;
                for (int k = 0; k < 64 * 64; k += 97) if (abs(p[k * 4 + 1] - want) > 2) bad = 1;      // green channel
                write(sv[1], &bad, 4);
            }
            _exit(0);
        }
        id<MTLDevice> dev = pick(); NSError *e = nil;
        id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]] error:&e];
        NSDictionary *pr = @{ (id)kIOSurfaceWidth: @(W), (id)kIOSurfaceHeight: @(H), (id)kIOSurfaceBytesPerElement: @4,
                              (id)kIOSurfacePixelFormat: @((unsigned)'BGRA'), (id)kIOSurfaceIsGlobal: @YES };
        IOSurfaceRef s = IOSurfaceCreate((CFDictionaryRef)pr); unsigned sid = IOSurfaceGetID(s); write(sv[0], &sid, 4);
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        id<MTLTexture> rt = [dev newTextureWithDescriptor:td iosurface:s plane:0];
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vs"]; pd.fragmentFunction = [lib newFunctionWithName:@"fill"];
        pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
        if (!ps) { printf("pipeline refused\n"); return 1; }
        id<MTLCommandQueue> q = [dev newCommandQueue]; int stale = 0;
        for (int i = 0; i < frames; i++) {
            id<MTLCommandBuffer> cb = [q commandBuffer];
            MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor new];
            rp.colorAttachments[0].texture = rt; rp.colorAttachments[0].loadAction = MTLLoadActionLoad; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
            [en setRenderPipelineState:ps]; float full[4] = { 0, 0, 1, 1 }; [en setVertexBytes:full length:16 atIndex:0];
            for (int k = 0; k < 60; k++) {
                float g = (k == 59) ? (40 + (i % 5) * 50) / 255.0f : 1.0f, col[4] = { 0, g, 0, 1 };
                [en setFragmentBytes:col length:16 atIndex:0]; [en drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            [en endEncoding]; [cb commit]; if (wait) [cb waitUntilCompleted];
            int bad; write(sv[0], &i, 4); if (read(sv[0], &bad, 4) != 4 || bad < 0) { printf("consumer failed\n"); return 1; }
            stale += bad; [cb waitUntilCompleted];
        }
        int end = -1; write(sv[0], &end, 4);
        printf("%s: stale reads %d of %d\n", wait ? "producer waits (control)" : "producer does not wait", stale, frames);
    }
    return 0;
}
