/* macOS 27.2, run outside an app bundle:
   cc -Wall -Werror tests/native/dock_xpc.c -o dock_xpc && ./dock_xpc
   Read this test process's actual service stubs without starting a second Dock. */
#include "../../source/interp/dock_xpc.h"

extern void xpc_init_services(void);

static int has_helper(void)
{
    char command[80], line[1024];
    snprintf(command, sizeof command, "/bin/launchctl print pid/%d", getpid());
    FILE *fp = popen(command, "r");
    if (!fp) return -1;
    int found = 0;
    while (fgets(line, sizeof line, fp)) {
        if (!strcmp(line + strspn(line, " \t"), "com.apple.dock.helper\n"))
            found = 1;
    }
    int failed = ferror(fp);
    return pclose(fp) || failed ? -1 : found;
}

int main(void)
{
    xpc_init_services();
    if (has_helper() != 0) return 1;
    a2x_dock_xpc_services("/Applications/Dock.app/Contents/MacOS/Dock");
    a2x_dock_xpc_services("/System/Library/CoreServices/Dock.app/Contents/XPCServices/DockHelper.xpc/Contents/MacOS/DockHelper");
    if (has_helper() != 0) return 2;
    a2x_dock_xpc_services("/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock");
    if (has_helper() != 1) return 3;
    puts("DockHelper registered only for the system Dock");
    return 0;
}
