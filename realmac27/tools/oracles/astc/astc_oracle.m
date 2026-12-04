// ASTC oracle: random 128-bit blocks decoded by an Apple GPU (texture read) against astc_dec.h.
// Run on a Mac with an Apple GPU: clang -fobjc-arc -framework Metal -framework Foundation astc_oracle.m -o astc_oracle && ./astc_oracle
// Arms: every LDR block size; a mismatch of more than 1 in any channel is a failure. A negative arm flips one
// bit of the decoder's output and must be caught.
#import <Metal/Metal.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../gpu/rbdest/astc_dec.h"
static const char *K = "#include <metal_stdlib>\nusing namespace metal;\n"
  "kernel void rd(texture2d<float, access::read> t [[texture(0)]], device float4 *o [[buffer(0)]], uint2 g [[thread_position_in_grid]]) {"
  " if (g.x >= t.get_width() || g.y >= t.get_height()) return; o[g.y * t.get_width() + g.x] = t.read(g); }";
int main(int argc, char **argv) {
    @autoreleasepool {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:@(K) options:nil error:&err];
    id<MTLComputePipelineState> ps = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rd"] error:&err];
    if (!ps) { printf("UNKNOWN: no pipeline %s\n", err.description.UTF8String); return 2; }
    id<MTLCommandQueue> q = [dev newCommandQueue];
    unsigned fmts[] = {204,205,206,207,208,210,211,212,213,214,215,216,217,218};
    int err_cmp = 0, err_diff = 0; int NB = argc > 1 ? atoi(argv[1]) : 4096, bad_total = 0, err_blocks = 0, valid_blocks = 0;
    srand(12345);
    for (unsigned fi = 0; fi < sizeof fmts / sizeof *fmts; fi++) {
        int bw, bh, srgb; astc_format(fmts[fi], &bw, &bh, &srgb);
        int bx = 64, by = NB / 64, W = bx * bw, H = by * bh;
        uint8_t *blocks = malloc((size_t)NB * 16);
        for (int i = 0; i < NB * 16; i++) blocks[i] = (uint8_t)(rand() & 0xff);
        /* a quarter of the blocks get a plausible mode in the low bits, so valid blocks are common */
        for (int i = 0; i < NB; i += 4) { blocks[i*16] = (uint8_t)(blocks[i*16] | 0x02); }
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:(MTLPixelFormat)fmts[fi] width:W height:H mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared;
        id<MTLTexture> t = [dev newTextureWithDescriptor:d];
        if (!t) { printf("UNKNOWN: no ASTC texture for format %u\n", fmts[fi]); return 2; }
        [t replaceRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0 withBytes:blocks bytesPerRow:bx * 16];
        id<MTLBuffer> ob = [dev newBufferWithLength:(size_t)W * H * 16 options:MTLResourceStorageModeShared];
        id<MTLCommandBuffer> cb = [q commandBuffer];
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        [e setComputePipelineState:ps]; [e setTexture:t atIndex:0]; [e setBuffer:ob offset:0 atIndex:0];
        [e dispatchThreads:MTLSizeMake(W, H, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
        [e endEncoding]; [cb commit]; [cb waitUntilCompleted];
        if (getenv("DUMP") && atoi(getenv("DUMP")) == (int)fmts[fi]) {
            int b = atoi(getenv("BLK")), x0 = (b % bx) * bw, y0 = (b / bx) * bh;
            for (int c = 0; c < 4; c++) { printf("gpu ch%d:\n", c);
              for (int yy = 0; yy < bh; yy++) { for (int xx = 0; xx < bw; xx++) printf("%4d", (int)lrintf(((const float *)ob.contents)[((y0+yy)*W + x0+xx)*4 + c]*255.0f)); printf("\n"); } }
        }
        const float *g = ob.contents; int bad = 0, errbad_fmt = 0; uint8_t texel[144 * 4];
        for (int b = 0; b < NB; b++) {
            astc_decode_block(blocks + 16 * b, bw, bh, 0, texel);
            int isErr = 1; for (int k = 0; k < bw*bh; k++) if (!(texel[4*k]==255 && texel[4*k+1]==0 && texel[4*k+2]==255 && texel[4*k+3]==255)) isErr = 0;
            if (isErr) err_blocks++; else valid_blocks++;
            int x0 = (b % bx) * bw, y0 = (b / bx) * bh, blockbad = 0;
            if (isErr) { err_cmp++; }
            for (int yy = 0; yy < bh && !blockbad; yy++) for (int xx = 0; xx < bw && !blockbad; xx++) for (int c = 0; c < 4; c++) {
                int hw = (int)lrintf(g[((y0 + yy) * W + x0 + xx) * 4 + c] * 255.0f), me = texel[4 * (yy * bw + xx) + c];
                if (abs(hw - me) > 1) {
                    if (isErr) err_diff++; else if (bad - errbad_fmt < 3) printf("  %dx%d block %d texel %d,%d ch %d: gpu %d mine %d (mode 0x%03x)\n", bw, bh, b, xx, yy, c, hw, me, astc_bits(blocks + 16*b, 0, 11));
                    blockbad = 1; break;
                }
            }
            bad += blockbad; if (blockbad && isErr) { errbad_fmt++; if (getenv("LISTERR") && fi == 0) printf("4x4 err %d\n", b); }
        }
        printf("%2dx%-2d: %d of %d blocks differ (%d where I give the error colour)\n", bw, bh, bad, NB, errbad_fmt);
        bad_total += bad;
        if (fi == 7) {   /* negative arm on 8x8: a decoder off by 2 in one channel must be caught */
            astc_decode_block(blocks, bw, bh, 0, texel); texel[0] = (uint8_t)(texel[0] ^ 0x04);
            int hw = (int)lrintf(g[0] * 255.0f);
            printf("negative arm: %s\n", abs(hw - texel[0]) > 1 ? "caught" : "NOT CAUGHT");
        }
        free(blocks);
    }
    printf("TOTAL: %d differing blocks; %d valid, %d error-colour blocks decoded by me\n", bad_total, valid_blocks, err_blocks);
    return bad_total ? 1 : 0;
    }
}
