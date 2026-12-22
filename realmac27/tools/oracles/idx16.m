#import <Metal/Metal.h>
// idx16 <idx16.metallib>: which table record does a fragment shader really read for each index?
// Built from idx16.metal (xcrun metal -c idx16.metal -o idx16.air; xcrun metallib idx16.air -o idx16.metallib).
// fvoid and fone index with a signed 16-bit value, as the system drawing library's gradient shaders do; fint and
// fushort use other index types. A correct GPU prints "wrong 0 of 1000" for all four. The older AMD compiler reads
// unrelated memory from index 128 up in the first and last.
// Which table record does each index really read? Every 32-byte record of the whole buffer holds its own position
// relative to the table base, so the output names the record that was read.
static float h2f(uint16_t h) { _Float16 x; memcpy(&x, &h, 2); return (float)x; }
static uint16_t f2h(float f) { _Float16 x = (_Float16)f; uint16_t h; memcpy(&h, &x, 2); return h; }
int main(int argc, char **argv) { @autoreleasepool {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); NSError *e = nil;
    id<MTLLibrary> lib = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&e];
    printf("device %s\n", dev.name.UTF8String);
    enum { W = 1000, BASE = 32768 };
    id<MTLBuffer> buf = [dev newBufferWithLength:65536 options:MTLResourceStorageModeShared], gb = [dev newBufferWithLength:256 options:MTLResourceStorageModeShared];
    uint16_t *t = buf.contents; memset(t, 0, 65536);
    for (int r = -1024; r < 1024; r++) for (int j = 0; j < 4; j++) t[(BASE + r * 32) / 2 + j] = f2h(r / 1024.0f);
    struct { float pad[30]; uint32_t flags; uint16_t count; int16_t n; } g = { .flags = 0, .count = f2h(1000), .n = 1 };
    memcpy(gb.contents, &g, sizeof g);
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:W height:1 mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget; td.storageMode = MTLStorageModePrivate;
    id<MTLCommandQueue> q = [dev newCommandQueue];
    for (NSString *fn in @[@"fvoid", @"fint", @"fushort", @"fone"]) {
        MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = [lib newFunctionWithName:@"vmain"]; pd.fragmentFunction = [lib newFunctionWithName:fn]; pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
        id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&e];
        id<MTLTexture> tex = [dev newTextureWithDescriptor:td]; id<MTLBuffer> out = [dev newBufferWithLength:W * 8 options:MTLResourceStorageModeShared];
        MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor new]; rp.colorAttachments[0].texture = tex; rp.colorAttachments[0].loadAction = MTLLoadActionClear; rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLCommandBuffer> cb = [q commandBuffer]; id<MTLRenderCommandEncoder> en = [cb renderCommandEncoderWithDescriptor:rp];
        [en setRenderPipelineState:ps]; [en setFragmentBuffer:gb offset:0 atIndex:0]; [en setFragmentBuffer:buf offset:BASE atIndex:3];
        [en drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [en endEncoding];
        id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
        [bl copyFromTexture:tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(W, 1, 1) toBuffer:out destinationOffset:0 destinationBytesPerRow:W * 8 destinationBytesPerImage:W * 8];
        [bl endEncoding]; [cb commit]; [cb waitUntilCompleted];
        const uint16_t *o = out.contents; int prev = 99999, wrong = 0; printf("%s: index -> record read, at each change of the offset:", fn.UTF8String);
        for (int x = 0; x < W; x++) { int got = (int)lrintf(h2f(o[x * 4]) * 1024); if (got != x) wrong++; if (got - x != prev) { printf(" %d->%d", x, got); prev = got - x; } }
        printf(" | wrong %d of %d\n", wrong, W);
    }
} return 0; }
