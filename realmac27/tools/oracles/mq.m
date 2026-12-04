// Ordering oracle: one thread, command buffer 1 clears texture T to colour i, command buffer 2 copies T to O; both
// committed back to back with no wait between them. Arm "two" puts them on different queues, arm "one" on the same.
#import <Metal/Metal.h>
static int run(id<MTLDevice> d, BOOL two, int iters, int extra) {
    id<MTLCommandQueue> qa = [d newCommandQueue], qb = two ? [d newCommandQueue] : qa;
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:512 height:512 mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModePrivate;
    id<MTLTexture> T = [d newTextureWithDescriptor:td];
    td.storageMode = MTLStorageModeManaged; id<MTLTexture> O = [d newTextureWithDescriptor:td];
    int stale = 0;
    for (int i = 1; i <= iters; i++) {
        double c = (i % 250 + 1) / 255.0;
        id<MTLCommandBuffer> b = [qb commandBuffer];
        for (int k = 0; k <= extra; k++) {          // extra passes make the first buffer heavier
            MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture = T; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(k == extra ? c : 0, 0, 0, 1);
            [[b renderCommandEncoderWithDescriptor:rp] endEncoding];
        }
        [b commit];
        id<MTLCommandBuffer> a = [qa commandBuffer]; id<MTLBlitCommandEncoder> bl = [a blitCommandEncoder];
        [bl copyFromTexture:T sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(512, 512, 1) toTexture:O destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
        [bl synchronizeResource:O]; [bl endEncoding]; [a commit]; [a waitUntilCompleted];
        unsigned char px[4]; [O getBytes:px bytesPerRow:4 fromRegion:MTLRegionMake2D(256, 256, 1, 1) mipmapLevel:0];
        if (px[2] != (unsigned char)(i % 250 + 1)) stale++;
    }
    return stale;
}
int main(int argc, char **argv) { @autoreleasepool {
    id<MTLDevice> d = nil; for (id<MTLDevice> x in MTLCopyAllDevices()) if (!x.isHeadless) d = x;
    if (!d) d = MTLCreateSystemDefaultDevice();
    int n = argc > 1 ? atoi(argv[1]) : 2000;
    printf("device %s\n", d.name.UTF8String);
    for (int extra = 0; extra <= 40; extra += 20) {
        printf("extra passes %2d: one queue stale %d/%d   two queues stale %d/%d\n", extra, run(d, NO, n, extra), n, run(d, YES, n, extra), n);
    } } return 0; }
