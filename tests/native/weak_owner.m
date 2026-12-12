// macOS 27.2 (26B123), x86_64. Build the host with A2X_APP_PROFILE=Finder.
// clang -fobjc-arc -framework Foundation -arch arm64 weak_owner.m -o /tmp/weak_owner
// OBJC_DEBUG_WEAK_ERRORS=FATAL ./a2xhost-mac /tmp/weak_owner
// Compile again with -arch x86_64 for the native control.
#import <Foundation/Foundation.h>
#include <stdio.h>

static int destroyed;
@interface Token : NSObject
@end
@implementation Token
- (void)dealloc { ++destroyed; }
@end

@interface WeakOwner : NSObject {
@public
    __weak NSObject *target;
    Token *token;
}
@end
@implementation WeakOwner
@end
@interface ChildOwner : WeakOwner
@end
@implementation ChildOwner
@end

int main(void) {
    int mismatches = 0;
    for (int i = 0; i < 200; ++i) {
        @autoreleasepool {
            NSObject * __attribute__((objc_precise_lifetime)) target = [NSObject new];
            int before = destroyed;
            @autoreleasepool {
                WeakOwner *owner = (i & 1) ? [WeakOwner new] : [ChildOwner new];
                owner->target = target;
                owner->token = [Token new];
                if (owner->target != target) return 2;
                if ((i & 2) == 0) {
                    target = nil;
                    if (owner->target != nil) return 3;
                }
                owner = nil;
            }
            if (destroyed != before + 1) ++mismatches;
            target = nil;
        }
    }
    printf("weak owners=200 released=%d mismatches=%d\n", destroyed, mismatches);
    return mismatches == 0 ? 0 : 1;
}
