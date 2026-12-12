// From tests/native, build in an empty directory for each architecture.
//   out=$(mktemp -d)
//   clang -arch arm64 -fobjc-arc -c dock_rect.m -o "$out/driver.o"
//   swiftc -target arm64-apple-macosx27.2 -O -parse-as-library -import-objc-header dock_rect.h dock_rect.swift "$out/driver.o" -o "$out/DockHelper"
// Run the arm64 test with a2xhost-mac and the x86_64 control directly.
// The test executable's basename selects the same argument decoding as the service.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include "dock_rect.h"

extern void *makeMenuProbe(void);
static FloatRect expected;
static NSData *menu, *container;
static int calls, matches, replies;

void recordMenuRect(FloatRect rect, long direction, int dark, long orientation,
                    int keyboard, int touch, void *data, void *token) {
    ++calls;
    if (memcmp(&rect, &expected, sizeof rect) == 0 &&
        direction == 13 && dark && orientation == 17 && !keyboard && touch &&
        data == (__bridge void *)menu && token == (__bridge void *)container) {
        ++matches;
    } else {
        fprintf(stderr, "call %d received %.9g %.9g %.9g %.9g\n",
                calls, rect.left, rect.top, rect.right, rect.bottom);
    }
}

int main(void) {
    @autoreleasepool {
        id probe = CFBridgingRelease(makeMenuProbe());
        SEL sel = sel_registerName("popupWithMenu:direction:rect:dark:orientation:fromKeyboard:"
                                   "touchInitiated:accessibilityContainer:withReply:");
        NSMethodSignature *signature = [probe methodSignatureForSelector:sel];
        if (signature.numberOfArguments != 11) return 2;
        NSInvocation *invocation = [NSInvocation invocationWithMethodSignature:signature];
        invocation.selector = sel;
        menu = [@"menu" dataUsingEncoding:NSUTF8StringEncoding];
        container = [@"container" dataUsingEncoding:NSUTF8StringEncoding];
        long direction = 13, orientation = 17;
        _Bool yes = 1, no = 0;
        void (^reply)(NSData *) = ^(NSData *data) { if (data == menu) ++replies; };
        [invocation setArgument:&menu atIndex:2];
        [invocation setArgument:&direction atIndex:3];
        [invocation setArgument:&yes atIndex:5];
        [invocation setArgument:&orientation atIndex:6];
        [invocation setArgument:&no atIndex:7];
        [invocation setArgument:&yes atIndex:8];
        [invocation setArgument:&container atIndex:9];
        [invocation setArgument:&reply atIndex:10];
        const FloatRect inputs[] = {
            {1092.25f, 985.5f, 1150.75f, 1064.125f},
            {-350.5f, 403.25f, -286.5f, 467.25f},
            {2236, -85, 2300, -21},
        };
        int count = (int)(sizeof inputs / sizeof inputs[0]);
        for (int i = 0; i < count; ++i) {
            expected = inputs[i];
            [invocation setArgument:&expected atIndex:4];
            [invocation invokeWithTarget:probe];
        }
        printf("calls=%d matches=%d replies=%d\n", calls, matches, replies);
        return calls == count && matches == count && replies == count ? 0 : 1;
    }
}
