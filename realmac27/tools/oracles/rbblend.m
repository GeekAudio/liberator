// rbtest [patch] [modes...]: draw through the drawing library on the GPU into an image and print pixels.
// A blue square, then a half-transparent red square over its right half with each given blend mode (default 0 and 2).
// "patch" clears the "framebuffer read available" add in EncoderData first (18-byte anchor, must occur once).
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <CoreGraphics/CoreGraphics.h>
#import <objc/message.h>
#import <mach-o/dyld.h>
#import <mach-o/loader.h>
#import <mach/mach.h>
#import <dlfcn.h>
typedef struct { float r, g, b, a; } RBColor;
static int patch(void) {
    static const unsigned char an[] = { 0xb9,0xff,0x3f,0xff,0xff,0x23,0x4b,0x50,0xc1,0xe0,0x0e,0x01,0xc8,0x05,0x00,0x80,0x00,0x00 };
    for (uint32_t i = 0; i < _dyld_image_count(); i++) {
        const char *nm = _dyld_get_image_name(i);
        if (!nm || !strstr(nm, "/RenderBox.framework/")) continue;
        const struct mach_header_64 *mh = (const void *)_dyld_get_image_header(i); intptr_t sl = _dyld_get_image_vmaddr_slide(i);
        const struct load_command *lc = (const void *)(mh + 1);
        for (uint32_t c = 0; c < mh->ncmds; c++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
            const struct segment_command_64 *sg = (const void *)lc;
            if (lc->cmd != LC_SEGMENT_64 || strcmp(sg->segname, "__TEXT")) continue;
            unsigned char *t = (unsigned char *)(sg->vmaddr + sl), *hit = 0; int n = 0;
            for (uint64_t o = 0; o + sizeof an <= sg->vmsize; o++) if (!memcmp(t + o, an, sizeof an)) { n++; hit = t + o; }
            if (n != 1) { printf("anchor count %d\n", n); return 0; }
            vm_address_t pg = (vm_address_t)(hit + 15) & ~0xfffUL;
            kern_return_t kr = vm_protect(mach_task_self(), pg, 0x1000, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
            if (kr) { printf("vm_protect %d\n", kr); return 0; }
            hit[15] = 0;
            vm_protect(mach_task_self(), pg, 0x1000, 0, VM_PROT_READ | VM_PROT_EXECUTE);
            return 1;
        }
    }
    return 0;
}
int main(int argc, char **argv) { @autoreleasepool {
    if (!dlopen("/System/Library/PrivateFrameworks/RenderBox.framework/RenderBox", RTLD_NOW)) { printf("no library\n"); return 1; }
    int a = 1;
    if (argc > 1 && !strcmp(argv[1], "load")) {       // the helper alone: it sets the shader state itself
        printf("helper %s\n", dlopen(getenv("RBDEST") ?: "/usr/local/lib/nullmoth/rbdest.dylib", RTLD_NOW) ? "loaded" : dlerror());
        a = 2;
    } else if (argc > 1 && (!strcmp(argv[1], "patch") || !strcmp(argv[1], "shim"))) {
        printf("patched %d\n", patch());
        if (!strcmp(argv[1], "shim")) printf("shim %s\n", dlopen(getenv("RBDEST") ?: "/Users/Shared/b8/rbdest.dylib", RTLD_NOW) ? "loaded" : dlerror());
        a = 2;
    }
    int modes[48], nm = 0; for (; a < argc && nm < 48; a++) modes[nm++] = atoi(argv[a]);
    if (!nm) { modes[0] = 0; modes[1] = 2; nm = 2; }
    Class RBDevice = objc_getClass("RBDevice"), RBShape = objc_getClass("RBShape"), RBFill = objc_getClass("RBFill");
    id dev = ((id (*)(id, SEL))objc_msgSend)((id)RBDevice, sel_registerName("sharedDefaultDevice"));
    printf("device %s\n", dev ? [[[((id (*)(id, SEL))objc_msgSend)(dev, sel_registerName("device")) name] description] UTF8String] : "nil");
    if (getenv("RBTEST_STOP")) { fflush(stdout); raise(SIGSTOP); }
    for (int k = 0; k < nm; k++) {
        int mode = modes[k];
        void (^draw)(id) = ^(id list) {
            id s1 = [RBShape new], f1 = [RBFill new], s2 = [RBShape new], f2 = [RBFill new];
            ((void (*)(id, SEL, CGRect))objc_msgSend)(s1, sel_registerName("setRect:"), CGRectMake(8, 8, 48, 48));
            ((void (*)(id, SEL, RBColor))objc_msgSend)(f1, sel_registerName("setColor:"), (RBColor){ 0, 0, 1, 1 });
            ((void (*)(id, SEL, id, id, float, int))objc_msgSend)(list, sel_registerName("drawShape:fill:alpha:blendMode:"), s1, f1, 1.0f, 0);
            ((void (*)(id, SEL, CGRect))objc_msgSend)(s2, sel_registerName("setRect:"), CGRectMake(32, 8, 24, 48));
            ((void (*)(id, SEL, RBColor))objc_msgSend)(f2, sel_registerName("setColor:"), (RBColor){ 1, 0, 0, 1 });
            ((void (*)(id, SEL, id, id, float, int))objc_msgSend)(list, sel_registerName("drawShape:fill:alpha:blendMode:"), s2, f2, 0.5f, mode);
        };
        CGImageRef img = ((CGImageRef (*)(id, SEL, CGRect, id, id))objc_msgSend)(dev, sel_registerName("renderImageInRect:options:renderer:"), CGRectMake(0, 0, 64, 64), nil, draw);
        // CPU reference: the same drawing through a display list rendered into a bitmap context.
        unsigned char ref[64 * 64 * 4]; memset(ref, 0, sizeof ref);
        { CGColorSpaceRef cs0 = CGColorSpaceCreateDeviceRGB();
          CGContextRef c0 = CGBitmapContextCreate(ref, 64, 64, 8, 256, cs0, kCGImageAlphaPremultipliedLast);
          CGContextTranslateCTM(c0, 0, 64); CGContextScaleCTM(c0, 1, -1);
          id list = [objc_getClass("RBDisplayList") new]; draw(list);
          ((void (*)(id, SEL, CGContextRef, id))objc_msgSend)(list, sel_registerName("renderInContext:options:"), c0, nil); }
        const unsigned char *rr = ref + (32 * 64 + 44) * 4;
        if (!img) { printf("mode %d: no image\n", mode); continue; }
        unsigned char px[64 * 64 * 4]; memset(px, 0, sizeof px);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef cx = CGBitmapContextCreate(px, 64, 64, 8, 256, cs, kCGImageAlphaPremultipliedLast);
        CGContextDrawImage(cx, CGRectMake(0, 0, 64, 64), img);
        const unsigned char *o = px + (32 * 64 + 2) * 4, *l = px + (32 * 64 + 20) * 4, *r = px + (32 * 64 + 44) * 4;
        int bad = abs(r[0] - rr[0]) > 6 || abs(r[1] - rr[1]) > 6 || abs(r[2] - rr[2]) > 6 || abs(r[3] - rr[3]) > 6 || l[2] < 249 || o[3] != 0;
        printf("mode %2d: gpu %3d,%3d,%3d,%3d cpu %3d,%3d,%3d,%3d blue %d,%d,%d,%d outside-alpha %d %s\n", mode, r[0], r[1], r[2], r[3], rr[0], rr[1], rr[2], rr[3], l[0], l[1], l[2], l[3], o[3], bad ? "WRONG" : "ok");
    }
} return 0; }
