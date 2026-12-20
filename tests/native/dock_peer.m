// Compare the caller's launchd service stubs in fresh processes. No UI or Dock.
#import <AppKit/AppKit.h>
#include <assert.h>
#include <objc/runtime.h>
#include "../../source/interp/dock_peer.h"

extern void xpc_init_services(void);

static void main_registration(void) {
    void *image = dlopen("/System/Library/PrivateFrameworks/WritingToolsUI.framework/"
                         "Versions/A/WritingToolsUI", RTLD_LAZY | RTLD_LOCAL);
    assert(image);
    xpc_init_services();
    dlclose(image);
}

int main(int argc, char **argv) {
    @autoreleasepool {
        assert(argc == 2);
        __block id worker_service = nil;
        if (!strcmp(argv[1], "normal")) {
            a2x_dock_prepare_metal(NULL);
            main_registration();
        } else {
            BOOL race = !strcmp(argv[1], "race");
            assert(race || !strcmp(argv[1], "early"));
            dispatch_group_t group = dispatch_group_create();
            dispatch_group_async(group, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
                @autoreleasepool {
                    a2x_dock_prepare_peer(NULL);
                    worker_service = a2x_dock_menu_service();
                }
            });
            if (race) {
                main_registration();
                assert(a2x_dock_menu_service());
            }
            assert(!dispatch_group_wait(group, dispatch_time(DISPATCH_TIME_NOW, 15 * NSEC_PER_SEC)));
            assert(worker_service);
        }
        Class cls = NSClassFromString(@"BKSTouchDeliveryObservationService");
        id service = ((id (*)(id, SEL))objc_msgSend)(cls, sel_registerName("sharedInstance"));
        assert(service && (!worker_service || worker_service == service));
        assert(objc_lookUpClass("WTWritingToolsViewController"));
        assert(objc_lookUpClass("LNProcessInstanceRegistryClient"));
        assert(objc_lookUpClass("_AppIntentsAppKitBridgeLoader"));

        char command[80];
        snprintf(command, sizeof command, "/bin/launchctl print pid/%d", getpid());
        return system(command) != 0;
    }
}
