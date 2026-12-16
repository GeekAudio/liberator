/* nvgo [level]: asks the NVRM kernel extension to go to a level (2 when none is given) through its user client's
 * method 0. Used by the start-up scripts. Exit: 0 done, 1 the driver refused, 2 no NVRM service, 3 it could not be
 * opened (it needs root).
 *
 *   cc -arch x86_64 -o nvgo nvgo.c -framework IOKit -framework CoreFoundation
 */
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    uint64_t level = argc > 1 ? strtoull(argv[1], NULL, 0) : 2;
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("NVRM"));
    if (!service) {
        fprintf(stderr, "no NVRM service in the registry\n");
        return 2;
    }
    io_connect_t connection = 0;
    kern_return_t kr = IOServiceOpen(service, mach_task_self(), 0, &connection);
    IOObjectRelease(service);
    if (kr) {
        fprintf(stderr, "IOServiceOpen -> 0x%x (run with sudo)\n", kr);
        return 3;
    }
    kr = IOConnectCallScalarMethod(connection, 0, &level, 1, NULL, NULL);
    printf("go(%llu) -> 0x%x%s\n", level, kr, kr == 0 ? " (success)" : "");
    IOServiceClose(connection);
    return kr == 0 ? 0 : 1;
}
