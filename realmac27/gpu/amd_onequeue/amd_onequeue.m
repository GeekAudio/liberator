// amd_onequeue.dylib - loaded by AMDMTLBronzeDriver through an added LC_LOAD_DYLIB (see ../amdil_rtfix/addlc.py).
//
// macOS 27's WindowServer submits GPU work on two Metal command queues from one thread: Core Animation renders
// layer surfaces (backdrop captures, glass) on its own queue and the compositor draws the display on another.
// This AMD driver orders work only within a queue. Measured on the FirePro D300 (tools/oracles/mq.m): a clear on
// one queue followed by a copy on another read the old contents 7 times in 6000; on a single queue 0 in 6000.
// On screen that is glass backgrounds flipping between correct, flat and black from frame to frame.
//
// In WindowServer only, every command queue request for a device returns that device's one queue, which restores
// the single-queue ordering this driver was written for. Other processes are untouched.
#import <Metal/Metal.h>
#import <objc/runtime.h>
#import <os/log.h>
#import <stdlib.h>
#import <string.h>
#import <unistd.h>
#import <pthread.h>
#import <fcntl.h>
#import <time.h>
#import <stdio.h>
#import <dlfcn.h>

static id (*real_plain)(id, SEL);
static id (*real_count)(id, SEL, NSUInteger);
static id (*real_desc)(id, SEL, id);
static char queue_key;

// The device's shared queue; created by the first request, with that request's own parameters.
static id shared_queue(id dev, id (^make)(void)) {
    id q;
    @synchronized (dev) {
        q = objc_getAssociatedObject(dev, &queue_key);
        if (!q) {
            q = make();                                   // +1
            if (q) { objc_setAssociatedObject(dev, &queue_key, q, OBJC_ASSOCIATION_RETAIN); [q release]; }
        }
    }
    return [q retain];                                    // callers own what a "new" method returns
}
static id fake_plain(id self, SEL _cmd) { return shared_queue(self, ^{ return real_plain(self, _cmd); }); }
static id fake_count(id self, SEL _cmd, NSUInteger n) { return shared_queue(self, ^{ return real_count(self, _cmd, n); }); }
static id fake_desc(id self, SEL _cmd, id d) { return shared_queue(self, ^{ return real_desc(self, _cmd, d); }); }

// Frame recorder (diagnostic). Present only when /Library/NullMoth/amd-frames existed at start, and recording only
// while /tmp/amd-frames-on exists. For every command buffer that drew into a large surface-backed target it copies
// 32 single-pixel rows of that target out after the drawing, and writes one line per frame to /tmp/amd-frames.log:
// time, target, size, then for each of 32 x 32 cells a 16-bit hash and the mean of the second byte. A cell that
// goes A, B, A on a still screen is flicker, and its position says where.
static id (*real_enc)(id, SEL, id);
static void (*real_commit)(id, SEL);
static void (*real_sched)(id, SEL, id);
static void (*real_done)(id, SEL, id);
static __thread int in_handler;
static int sched_wait;
// polls of 50 us before the wait gives up: 600 = 30 ms. The lock screen's glass keeps the GPU busy enough that a
// buffer is scheduled later than 5 ms (the first cap): 45 waits gave up and its notification banner flashed between two
// tints (24 of 210 frames); with 30 ms none did on the banner. /Library/NullMoth/amd-schedwait-us (100 us to 50 ms)
// overrides it for measuring.
static int sched_polls = 600;
static char mark_key;
static int getenv_ringsync_off(void) { static int v = -1; if (v < 0) v = getenv("AMD_RINGSYNC_OFF") != NULL; return v; }
static int rec_armed(void) {
    static int n, on;
    if ((n++ & 31) == 0) on = access("/tmp/amd-frames-on", F_OK) == 0 || access("/tmp/amd-frames-full", F_OK) == 0;
    return on;
}
// Screen-buffer sync. WindowServer draws each frame into the next buffer of the screen's ring and redraws only
// what changed, trusting that buffer to hold what it showed last time it was used. On this driver the ring has
// four buffers and some changes reached only two of them: the other two kept an older picture and the screen
// alternated between the two every frame (measured with the recorder: 854 of 1024 cells differ between the pairs,
// pairs equal to each other). Before the first pass of a frame into a ring buffer, the newest finished frame is
// copied into it, so whatever is not redrawn is already current; redrawing more than changed is harmless.
// Ring buffers are recognised by their surface name, given on the first line of /Library/NullMoth/amd-ringsync
// (read every 64 frames; no file or an empty line = off). Every new render target's size and surface name are
// written once to /tmp/amd-targets.log so the name can be read off the running system.
static char sync_key, tgt_key;
static id g_last_screen;
static pthread_mutex_t g_sync_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_ring_name[128];
static void ring_name_refresh(void) {
    static unsigned n;
    if ((n++ & 63) != 0) return;
    char buf[128] = {0};
    FILE *f = fopen("/Library/NullMoth/amd-ringsync", "r");
    if (f) { if (!fgets(buf, sizeof buf, f)) buf[0] = 0; fclose(f); buf[strcspn(buf, "\r\n")] = 0; }
    memcpy(g_ring_name, buf, sizeof buf);
}
static void surface_name_uncached(id<MTLTexture> t, char *out, size_t n);
static void surface_name(id<MTLTexture> t, char *out, size_t n) {     /* cached per texture: called for every pass */
    static struct { void *p; uint32_t id; char name[64]; } cache[64]; static unsigned next;
    IOSurfaceRef sf = [t iosurface]; uint32_t sid = sf ? IOSurfaceGetID(sf) : 0;   /* a reused pointer is another surface */
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    for (unsigned i = 0; i < 64; i++) if (cache[i].p == (void *)t && cache[i].id == sid) { snprintf(out, n, "%s", cache[i].name); pthread_mutex_unlock(&mu); return; }
    pthread_mutex_unlock(&mu);
    char nm[64]; surface_name_uncached(t, nm, sizeof nm);
    pthread_mutex_lock(&mu);
    cache[next].p = (void *)t; cache[next].id = sid; memcpy(cache[next].name, nm, sizeof nm); next = (next + 1) & 63;
    pthread_mutex_unlock(&mu);
    snprintf(out, n, "%s", nm);
}
static void surface_name_uncached(id<MTLTexture> t, char *out, size_t n) {
    out[0] = 0;
    IOSurfaceRef s = [t iosurface];
    if (!s) return;
    CFTypeRef v = IOSurfaceCopyValue(s, CFSTR("IOSurfaceName"));
    if (v) { if (CFGetTypeID(v) == CFStringGetTypeID()) CFStringGetCString(v, out, (CFIndex)n, kCFStringEncodingUTF8); CFRelease(v); }
}
static void note_target(id<MTLTexture> t, const char *name) {
    static void *seen[64]; static unsigned ns;
    for (unsigned i = 0; i < ns; i++) if (seen[i] == (void *)t) return;
    if (ns < 64) seen[ns++] = (void *)t; else return;
    int fd = open("/tmp/amd-targets.log", O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0644);
    if (fd >= 0) { char line[256]; int k = snprintf(line, sizeof line, "%p %lux%lu f%d iosurface %d name '%s'\n", (void *)t,
                   (unsigned long)[t width], (unsigned long)[t height], (int)[t pixelFormat], [t iosurface] != NULL, name);
                   ssize_t ig = write(fd, line, (size_t)k); (void)ig; close(fd); }
}
static void ring_sync(id cb, MTLRenderPassDescriptor *d) {
    MTLRenderPassColorAttachmentDescriptor *a0 = [[d colorAttachments] objectAtIndexedSubscript:0];
    id<MTLTexture> t = [a0 texture];
    if (!t || ![t iosurface] || [t textureType] != MTLTextureType2D) return;
    char name[128]; surface_name(t, name, sizeof name);
    note_target(t, name);
    ring_name_refresh();
    if (!g_ring_name[0] || strcmp(name, g_ring_name)) return;
    objc_setAssociatedObject(cb, &tgt_key, t, OBJC_ASSOCIATION_RETAIN);
    if ([a0 loadAction] != MTLLoadActionLoad || objc_getAssociatedObject(cb, &sync_key)) return;
    pthread_mutex_lock(&g_sync_mu);
    id<MTLTexture> last = [g_last_screen retain];
    pthread_mutex_unlock(&g_sync_mu);
    if (last && last != t && [last width] == [t width] && [last height] == [t height] && [last pixelFormat] == [t pixelFormat]) {
        id<MTLBlitCommandEncoder> bl = [(id<MTLCommandBuffer>)cb blitCommandEncoder];
        if (bl) {
            [bl copyFromTexture:last sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                     sourceSize:MTLSizeMake([t width], [t height], 1) toTexture:t destinationSlice:0 destinationLevel:0
              destinationOrigin:MTLOriginMake(0, 0, 0)];
            [bl endEncoding];
        }
    }
    [last release];
    objc_setAssociatedObject(cb, &sync_key, @1, OBJC_ASSOCIATION_RETAIN);
}
static void ring_committed(id cb) {
    id<MTLTexture> t = objc_getAssociatedObject(cb, &tgt_key);
    if (!t) return;
    pthread_mutex_lock(&g_sync_mu);
    if (g_last_screen != t) { [g_last_screen release]; g_last_screen = [t retain]; }
    pthread_mutex_unlock(&g_sync_mu);
}
static int g_rec_present;
static id fake_enc(id self, SEL _cmd, id desc) {
    if (!getenv_ringsync_off()) ring_sync(self, desc);
    if (g_rec_present && rec_armed()) {
        id<MTLTexture> t = [[[(MTLRenderPassDescriptor *)desc colorAttachments] objectAtIndexedSubscript:0] texture];
        if (t && [t iosurface] && [t width] >= 1280 && [t height] >= 720 && [t textureType] == MTLTextureType2D)
            objc_setAssociatedObject(self, &mark_key, t, OBJC_ASSOCIATION_RETAIN);
    }
    return real_enc(self, _cmd, desc);
}
static void (*real_submit)(id, SEL);
static __thread int in_submit;
// Bounded poll (at most 5 ms) for the buffer to be scheduled. Counters for the oracle: while the capture switch is
// on, the totals are written to /tmp/amd-sched.txt every 64 calls.
static void sched_poll(id self) {
    static unsigned long n_all, n_handler, n_timeout, n_slow;
    n_all++;
    if (in_handler) n_handler++;
    if (sched_wait && !in_handler) {
        int i = 0;
        for (; i < sched_polls && [(id<MTLCommandBuffer>)self status] < MTLCommandBufferStatusScheduled; i++) usleep(50);
        if (i == sched_polls) n_timeout++; else if (i > 20) n_slow++;
    }
    if ((n_all & 63) == 0 && access("/tmp/amd-frames-full", F_OK) == 0) {
        FILE *f = fopen("/tmp/amd-sched.txt", "w");
        if (f) { fprintf(f, "commits %lu in-handler %lu timeouts %lu slow %lu\n", n_all, n_handler, n_timeout, n_slow); fclose(f); }
    }
}
static void fake_commit(id self, SEL _cmd) {
    ring_committed(self);
    id<MTLTexture> t = objc_getAssociatedObject(self, &mark_key);
    if (t) {
        MTLPixelFormat f = [t pixelFormat];
        NSUInteger bpp = (f == MTLPixelFormatRGBA16Float) ? 8 : (f == MTLPixelFormatBGRA8Unorm || f == MTLPixelFormatBGRA8Unorm_sRGB ||
                          f == MTLPixelFormatRGBA8Unorm || f == MTLPixelFormatBGR10A2Unorm || f == MTLPixelFormatRGB10A2Unorm) ? 4 : 0;
        NSUInteger w = [t width], h = [t height];
        id<MTLBuffer> out = bpp ? [[(id<MTLCommandBuffer>)self device] newBufferWithLength:32 * w * bpp options:MTLResourceStorageModeShared] : nil;
        if (out) {
            id<MTLBlitCommandEncoder> bl = [(id<MTLCommandBuffer>)self blitCommandEncoder];
            for (NSUInteger r = 0; r < 32; r++)
                [bl copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, (h * (2 * r + 1)) / 64, 0)
                         sourceSize:MTLSizeMake(w, 1, 1) toBuffer:out destinationOffset:r * w * bpp
                  destinationBytesPerRow:w * bpp destinationBytesPerImage:w * bpp];
            [bl endEncoding];
            void *tp = (void *)t; int fmt = (int)f;
            [(id<MTLCommandBuffer>)self addCompletedHandler:^(id<MTLCommandBuffer> cb) {
                static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
                const unsigned char *p = [out contents];
                char line[32 * 32 * 6 + 128]; struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
                int n = snprintf(line, 120, "%ld.%03ld %p %lux%lu f%d ", (long)ts.tv_sec, ts.tv_nsec / 1000000, tp, (unsigned long)w, (unsigned long)h, fmt);
                for (NSUInteger r = 0; r < 32; r++) for (NSUInteger c = 0; c < 32; c++) {
                    const unsigned char *q = p + (r * w + (c * w) / 32) * bpp; NSUInteger len = (w / 32) * bpp;
                    unsigned hsh = 2166136261u, sum = 0;
                    for (NSUInteger k = 0; k < len; k++) { hsh = (hsh ^ q[k]) * 16777619u; if ((k % bpp) == 1) sum += q[k]; }
                    n += snprintf(line + n, 7, "%04x%02x", (hsh ^ (hsh >> 16)) & 0xffff, (unsigned)(sum / (w / 32)) & 0xff);
                }
                line[n++] = '\n';
                pthread_mutex_lock(&mu);
                int fd = open("/tmp/amd-frames.log", O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0644);
                if (fd >= 0) { off_t sz = lseek(fd, 0, SEEK_END); if (sz < 64 * 1024 * 1024) { ssize_t ig = write(fd, line, n); (void)ig; } close(fd); }
                pthread_mutex_unlock(&mu);
                [out release];
            }];
        }
        // Whole pictures, half size, while /tmp/amd-frames-full exists: "AMDF", seconds, milliseconds, target, width,
        // height, format (six 64-bit words after the tag), then the pixels. /tmp/amd-full.bin, at most 600 MB.
        if (bpp == 4 && access("/tmp/amd-frames-full", F_OK) == 0) {
            id<MTLBuffer> all = [[(id<MTLCommandBuffer>)self device] newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
            if (all) {
                id<MTLBlitCommandEncoder> bl = [(id<MTLCommandBuffer>)self blitCommandEncoder];
                [bl copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
                           toBuffer:all destinationOffset:0 destinationBytesPerRow:w * 4 destinationBytesPerImage:w * h * 4];
                [bl endEncoding];
                void *tp = (void *)t; int fmt = (int)f;
                [(id<MTLCommandBuffer>)self addCompletedHandler:^(id<MTLCommandBuffer> cb) {
                    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
                    const uint32_t *p = [all contents]; NSUInteger hw = w / 2, hh = h / 2;
                    uint32_t *half = malloc(hw * hh * 4);
                    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
                    if (half) {
                        for (NSUInteger y = 0; y < hh; y++) for (NSUInteger x = 0; x < hw; x++) half[y * hw + x] = p[(2 * y) * w + 2 * x];
                        uint64_t hd[6] = { (uint64_t)ts.tv_sec, (uint64_t)(ts.tv_nsec / 1000000), (uint64_t)(uintptr_t)tp, hw, hh, (uint64_t)fmt };
                        pthread_mutex_lock(&mu);
                        int fd = open("/tmp/amd-full.bin", O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0644);
                        if (fd >= 0) { off_t sz = lseek(fd, 0, SEEK_END);
                            if (sz < 600 * 1024 * 1024) { ssize_t ig = write(fd, "AMDF", 4); ig = write(fd, hd, sizeof hd); ig = write(fd, half, hw * hh * 4); (void)ig; }
                            close(fd); }
                        pthread_mutex_unlock(&mu);
                        free(half);
                    }
                    [all release];
                }];
            }
        }
        objc_setAssociatedObject(self, &mark_key, nil, OBJC_ASSOCIATION_RETAIN);
    }
    real_commit(self, _cmd);
    // This driver reads a managed buffer's announced bytes when the command buffer is scheduled, not when it is
    // committed. WindowServer keeps per-draw parameters in managed buffers used as rings and rewrites them for the
    // next frame straight after commit, so a frame was drawn with the next frame's parameters (tools/oracles/ring.m:
    // 3000 wrong of 3000; with this wait 0 of 2000, about 90 microseconds per commit). Not inside one of the driver's
    // own handlers: scheduling cannot advance there and the wait would never return (tools/oracles/nest.m).
    // The wait is a bounded poll (at most 5 ms), never waitUntilScheduled: that returns only after the buffer's
    // scheduled handlers have run, and a handler that needs the committing thread would hold it for ever.
    // WindowServer commits with commitAndWaitUntilSubmitted, which calls this commit (it only queues the buffer) and
    // sends it to the kernel afterwards: a wait here could never end (measured: 144 of 144 ran the full 5 ms and the
    // buffer was scheduled about 100 microseconds after the wait gave up). That caller waits after its own submit.
    if (!in_submit) sched_poll(self);
}
static void fake_submit(id self, SEL _cmd) {
    in_submit++;
    real_submit(self, _cmd);
    in_submit--;
    sched_poll(self);
}
static void fake_sched(id self, SEL _cmd, void (^h)(id<MTLCommandBuffer>)) {
    real_sched(self, _cmd, h ? ^(id<MTLCommandBuffer> b) { in_handler++; h(b); in_handler--; } : h);
}
static void fake_done(id self, SEL _cmd, void (^h)(id<MTLCommandBuffer>)) {
    real_done(self, _cmd, h ? ^(id<MTLCommandBuffer> b) { in_handler++; h(b); in_handler--; } : h);
}
static void install_recorder(void) {
    Class c = objc_getClass("BronzeMtlCmdBuffer"); Method m;
    if (!c) return;
    sched_wait = !getenv("AMD_SCHEDWAIT_OFF");
    { FILE *f = fopen("/Library/NullMoth/amd-schedwait-us", "r"); long us = 0;
      if (f) { if (fscanf(f, "%ld", &us) == 1 && us >= 100 && us <= 50000) sched_polls = (int)(us / 50); fclose(f); } }
    if ((m = class_getInstanceMethod(c, @selector(addScheduledHandler:)))) real_sched = (void *)method_setImplementation(m, (IMP)fake_sched);
    if ((m = class_getInstanceMethod(c, @selector(addCompletedHandler:)))) real_done = (void *)method_setImplementation(m, (IMP)fake_done);
    if (!real_sched || !real_done) sched_wait = 0;                 // without the handler guard the wait is not safe
    if ((m = class_getInstanceMethod(c, @selector(commit)))) real_commit = (void *)method_setImplementation(m, (IMP)fake_commit);
    if ((m = class_getInstanceMethod(c, @selector(commitAndWaitUntilSubmitted)))) real_submit = (void *)method_setImplementation(m, (IMP)fake_submit);
    g_rec_present = access("/Library/NullMoth/amd-frames", F_OK) == 0;
    if ((m = class_getInstanceMethod(c, @selector(renderCommandEncoderWithDescriptor:)))) real_enc = (void *)method_setImplementation(m, (IMP)fake_enc);
    if (!g_rec_present) return;
    os_log(OS_LOG_DEFAULT, "amd_onequeue: frame recorder present (encoder %d commit %d)", real_enc != 0, real_commit != 0);
}
static int install(void) {
    Class c = objc_getClass("BronzeMtlDevice");
    if (!c) return 0;
    install_recorder();
    Method m;
    if ((m = class_getInstanceMethod(c, @selector(newCommandQueue))))
        real_plain = (void *)method_setImplementation(m, (IMP)fake_plain);
    if ((m = class_getInstanceMethod(c, @selector(newCommandQueueWithMaxCommandBufferCount:))))
        real_count = (void *)method_setImplementation(m, (IMP)fake_count);
    if ((m = class_getInstanceMethod(c, NSSelectorFromString(@"newCommandQueueWithDescriptor:"))))
        real_desc = (void *)method_setImplementation(m, (IMP)fake_desc);
    os_log(OS_LOG_DEFAULT, "amd_onequeue: installed (plain %d count %d descriptor %d)", real_plain != 0, real_count != 0, real_desc != 0);
    return 1;
}
static void *wait_for_class(void *arg) {
    for (int i = 0; i < 5000; i++) { if (install()) return 0; usleep(1000); }   // at most 5 s
    os_log(OS_LOG_DEFAULT, "amd_onequeue: driver class never appeared - not installed");
    return 0;
}
__attribute__((constructor)) static void amd_onequeue_init(void) {
    // Every other program gets the drawing library's helper, which decides for itself whether it has work to do.
    if (strcmp(getprogname(), "WindowServer")) dlopen("/usr/local/lib/nullmoth/rbdest.dylib", RTLD_NOW | RTLD_LOCAL);
    if (strcmp(getprogname(), "WindowServer") && !getenv("AMD_ONEQUEUE_TEST")) return;   // the variable is for the oracle
    if (getenv("AMD_ONEQUEUE_OFF")) return;
    if (install()) return;
    pthread_t t; if (!pthread_create(&t, 0, wait_for_class, 0)) pthread_detach(t);
}
