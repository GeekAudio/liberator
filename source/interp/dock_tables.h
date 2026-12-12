#ifndef A2X_DOCK_TABLES_H
#define A2X_DOCK_TABLES_H

#include <string.h>

/* Enable before the first decode. The shared host also runs unrelated guests. */
static inline int a2x_dock_tables(const char *guest) {
    return !strcmp(guest, "/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock") ||
           !strcmp(guest, "/System/Library/CoreServices/Dock.app/Contents/XPCServices/"
                          "DockHelper.xpc/Contents/MacOS/DockHelper");
}

#endif
