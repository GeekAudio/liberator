#ifndef A2X_DOCK_PEER_H
#define A2X_DOCK_PEER_H

#include "dock_metal.h"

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
    }
    objc_autoreleasePoolPop(pool);
}

#endif
