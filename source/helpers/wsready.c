/* wsready - exit 0 once WindowServer has PUBLISHED com.apple.windowserver.active.
 *
 * WHY THIS EXISTS (measured on a 2013 Mac Pro, macOS 27.0 build 26A5425a):
 *    logind starts the login session 150 ms after WindowServer spawns, but WindowServer on that
 *    machine needs 19.7 s to publish com.apple.windowserver.active (macOS 26 on the same box: 9.1 s).
 *    loginwindow therefore cannot find the service, exit(0)s at 2570 ms, and launchd throttles the
 *    respawn by 8 s then 10 s. Those deaths break logind's XPC connection to com.apple.loginwindow;
 *    logind only notices at its own 80 s deadline, reports 4097 / "Session failed to start", and no
 *    user session is ever created -- no session, no Dock, no desktop.
 *
 * The predicate is the bootstrap lookup ITSELF, not a timer and not a log string: it is the exact
 *    thing loginwindow does and fails. A sleep would be a guess; this is the condition.
 */
#include <servers/bootstrap.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    /* Seconds to keep trying. 0 means "ask once and report". */
    int wait_s = (argc > 1) ? atoi(argv[1]) : 0;
    const char *name = (argc > 2) ? argv[2] : "com.apple.windowserver.active";

    for (int elapsed = 0; ; elapsed++) {
        mach_port_t port = MACH_PORT_NULL;
        kern_return_t kr = bootstrap_look_up(bootstrap_port, (char *)name, &port);
        if (kr == KERN_SUCCESS) {
            if (port != MACH_PORT_NULL)
                mach_port_deallocate(mach_task_self(), port);
            fprintf(stderr, "wsready: %s is up after %ds\n", name, elapsed);
            return 0;
        }
        if (elapsed >= wait_s) {
            /* Report, never pretend. The caller decides what to do with a timeout. */
            fprintf(stderr, "wsready: %s NOT up after %ds (kr=0x%x %s)\n",
                    name, elapsed, kr, bootstrap_strerror(kr));
            return 1;
        }
        sleep(1);
    }
}
