// The macOS 27.2 SDK's IOKit/pwr_mgt/RootDomain.h uses IOPMDriverAssertionType, IOPMDriverAssertionID and
// IOPMDriverAssertionLevel but no longer declares them (xnu declares them in that same header, iokit/IOKit/pwr_mgt/
// RootDomain.h: uint64_t, uint64_t, uint32_t). Declared here, identically, and force-included before any source, so
// this kext builds against the stock 27.2 SDK of the reference Mac instead of a 26.5 SDK with 27's PCI headers.
#ifndef A2X_ROOTDOMAIN_TYPES_H
#define A2X_ROOTDOMAIN_TYPES_H
#include <stdint.h>
typedef uint64_t IOPMDriverAssertionType;
typedef uint64_t IOPMDriverAssertionID;
typedef uint32_t IOPMDriverAssertionLevel;
#endif
