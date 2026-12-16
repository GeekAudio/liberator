/* rtwdbg [flags]
 * Prints how many frames the radio has delivered to RTW89Wifi and the driver's debug flags; with an argument, sets
 * the flags first. Flag 1 holds received frames back from the system (they are counted and dropped).
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <IOKit/IOKitLib.h>

#define RTWL_SEL_DEBUG 8

int main(int argc, char **argv)
{
	io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("RTW89Wifi"));
	if (!s) { fprintf(stderr, "rtwdbg: RTW89Wifi is not in the registry\n"); return 1; }
	io_connect_t c = 0;
	kern_return_t kr = IOServiceOpen(s, mach_task_self(), 0, &c);
	IOObjectRelease(s);
	if (kr != KERN_SUCCESS) { fprintf(stderr, "rtwdbg: IOServiceOpen 0x%x (root?)\n", kr); return 1; }
	uint64_t in = argc > 1 ? strtoull(argv[1], NULL, 0) : 0;
	uint64_t out[2] = { 0, 0 }; uint32_t outn = 2;
	kr = IOConnectCallScalarMethod(c, RTWL_SEL_DEBUG, &in, argc > 1 ? 1 : 0, out, &outn);
	if (kr != KERN_SUCCESS) { fprintf(stderr, "rtwdbg: call 0x%x\n", kr); return 1; }
	printf("frames delivered by the radio: %llu  flags: 0x%llx\n", (unsigned long long)out[0], (unsigned long long)out[1]);
	return 0;
}
