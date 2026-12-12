// macOS 27.2 (26B123), x86_64. Build the host with A2X_APP_PROFILE=Finder.
// clang++ -std=c++17 -fobjc-arc -framework Foundation -arch arm64 observer_lifetime.mm -o /tmp/observer_lifetime
// OBJC_DEBUG_WEAK_ERRORS=FATAL ./a2xhost-mac /tmp/observer_lifetime
// Compile again with -arch x86_64 for the native control.
#import <Foundation/Foundation.h>
#include <functional>
#include <stdio.h>

static int released;
struct Action {
    __weak id observer;
    explicit Action(id referent) : observer(referent) {}
    void operator()() const { if (!observer) abort(); }
    ~Action() { ++released; }
};

@interface Observer : NSObject {
@public
    std::function<void()> first;
    std::function<void()> second;
}
@end
@implementation Observer
@end
@interface SubObserver : Observer
@end
@implementation SubObserver
@end

int main() {
    int mismatches = 0;
    for (int i = 0; i < 100; ++i) {
        @autoreleasepool {
            NSObject * __attribute__((objc_precise_lifetime)) target = [NSObject new];
            int baseline = 0;
            @autoreleasepool {
                Observer *owner = (i & 1) ? [Observer new] : [SubObserver new];
                owner->first = Action(target);
                owner->second = Action(target);
                owner->first();
                owner->second();
                baseline = released;
                owner = nil;
            }
            if (released - baseline != 2) ++mismatches;
            target = nil;
        }
    }
    printf("observer pairs=100 cleanup mismatches=%d\n", mismatches);
    return mismatches == 0 ? 0 : 1;
}
