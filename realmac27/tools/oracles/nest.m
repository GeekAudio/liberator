// Does commit + waitUntilScheduled deadlock when done inside another buffer's scheduled or completed handler?
#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
int main(void) {
    @autoreleasepool {
        id<MTLDevice> dev = nil; for (id<MTLDevice> d in MTLCopyAllDevices()) if (!d.isHeadless) { dev = d; break; }
        id<MTLCommandQueue> q = [dev newCommandQueue]; __block int okS = 0, okC = 0;
        for (int i = 0; i < 200; i++) {
            dispatch_semaphore_t s1 = dispatch_semaphore_create(0), s2 = dispatch_semaphore_create(0);
            id<MTLCommandBuffer> cb = [q commandBuffer];
            [cb addScheduledHandler:^(id<MTLCommandBuffer> b) { id<MTLCommandBuffer> n = [q commandBuffer]; [n commit]; if (!getenv("NEST_COMMIT_ONLY")) [n waitUntilScheduled]; dispatch_semaphore_signal(s1); }];
            [cb addCompletedHandler:^(id<MTLCommandBuffer> b) { id<MTLCommandBuffer> n = [q commandBuffer]; [n commit]; if (!getenv("NEST_COMMIT_ONLY")) [n waitUntilScheduled]; dispatch_semaphore_signal(s2); }];
            [cb commit];
            okS += dispatch_semaphore_wait(s1, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC)) == 0;
            okC += dispatch_semaphore_wait(s2, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC)) == 0;
            if (okS + okC < 2 * (i + 1)) break;
        }
        printf("inside scheduled handler: %d of 200 returned; inside completed handler: %d of 200 returned\n", okS, okC);
    }
    return 0;
}
