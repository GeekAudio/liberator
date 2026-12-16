#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <stdio.h>
#import <unistd.h>

__attribute__((constructor))
static void initializeChargingService(void) {
    @autoreleasepool {
        Class service = NSClassFromString(@"OSChargingPredictorService");
        SEL selector = NSSelectorFromString(@"sharedInstance");
        if (!service || ![service respondsToSelector:selector]) {
            fprintf(stderr, "charging-init: missing original service class or sharedInstance\n");
            _exit(78);
        }
        @try {
            id instance = ((id (*)(id, SEL))objc_msgSend)((id)service, selector);
            if (!instance) {
                fprintf(stderr, "charging-init: original sharedInstance returned nil\n");
                _exit(78);
            }
            fprintf(stderr, "charging-init: original sharedInstance initialized\n");
        } @catch (NSException *exception) {
            fprintf(stderr, "charging-init: original sharedInstance raised %s\n",
                    [[exception name] UTF8String]);
            _exit(78);
        }
    }
}
