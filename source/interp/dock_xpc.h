#ifndef A2X_DOCK_XPC_H
#define A2X_DOCK_XPC_H

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* On 26B123 the PID domain originates at the interpreter, even with CFProcessPath
   set to Dock. CopyMenu succeeds, but lookup of com.apple.dock.helper returns
   ESRCH and the tile stays pressed. Register the enclosing bundle with libxpc
   before Dock creates its connection. launchd still owns the service lifetime. */
#define A2X_DOCK_BUNDLE "/System/Library/CoreServices/Dock.app"
static inline void a2x_dock_xpc_services(const char *guest)
{
    if (strcmp(guest, A2X_DOCK_BUNDLE "/Contents/MacOS/Dock") != 0)
        return;
    if (access(A2X_DOCK_BUNDLE "/Contents/XPCServices/DockHelper.xpc", F_OK) != 0)
        return;

    void (*add_bundle)(const char *, uint64_t) = dlsym(RTLD_DEFAULT, "xpc_add_bundle");
    if (!add_bundle) {
        fputs("[host] cannot register Dock's XPC services: xpc_add_bundle unavailable\n", stderr);
        return;
    }
    add_bundle(A2X_DOCK_BUNDLE, 0);
}
#undef A2X_DOCK_BUNDLE

#endif
