#ifndef A2X_DOCK_PEER_H
#define A2X_DOCK_PEER_H

#include "dock_metal.h"
#include <objc/message.h>
#include <objc/runtime.h>

/* On 26B123 NSMenuTrackingSession's first touch monitor synchronously looks
   up the BackBoard endpoint. When launchd is spawning SetStoreUpdateService
   that lookup stalls the menu's main thread. Resolve the existing framework's
   dispatch_once singleton after XPC registration. AppKit still owns the
   monitor, its context IDs and its lifetime. Never load an extra image. */
static inline id a2x_dock_menu_service(void) {
    Class cls = objc_lookUpClass("BKSTouchDeliveryObservationService");
    if (!cls) return nil;
    SEL shared = sel_registerName("sharedInstance");
    Method method = class_getClassMethod(cls, shared);
    if (!method || method_getNumberOfArguments(method) != 2) return nil;
    const char *types = method_getTypeEncoding(method);
    if (!types || types[0] != '@') return nil;
    return ((id (*)(id, SEL))objc_msgSend)((id)cls, shared);
}

/* On 26B123, activating DockHelper's first listener synchronously registers
   the process's XPC services with launchd. Calling xpc_init_services alone
   just moves the stall to libxpc's dyld callback when AppKit loads App Intents
   and Writing Tools. WritingToolsUI brings in both App Intents images. Load
   the same dependency after device enumeration, then let libxpc register the
   resulting set while the main thread is still launching NSApplication.
   Leave the listener, subsequent image callbacks and fallback to libxpc. */
static inline void a2x_dock_prepare_peer(void *context) {
    a2x_dock_prepare_metal(context);
    void (*init_services)(void) = dlsym(RTLD_DEFAULT, "xpc_init_services");
    if (!init_services) return;

    void *pool = objc_autoreleasePoolPush();
    void *tools = dlopen("/System/Library/PrivateFrameworks/WritingToolsUI.framework/"
                         "Versions/A/WritingToolsUI", RTLD_LAZY | RTLD_LOCAL);
    if (tools) {
        init_services();
        dlclose(tools);
        a2x_dock_menu_service();
    }
    objc_autoreleasePoolPop(pool);
}

#endif
