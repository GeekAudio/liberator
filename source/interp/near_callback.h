#ifndef A2X_NEAR_CALLBACK_H
#define A2X_NEAR_CALLBACK_H

#include "guest_code.h"

/* The linked callbacks are too far away for a Swift relative pointer. The
   local pool has a read-only code area and a separate index per stub. */
#define A2X_NEAR_AT (A2X_GUEST_BASE + 0x20000000UL)
#define NEAR_SLOTS 4096
#define NEAR_STUB 32
#define A2X_NEAR_LEN (NEAR_SLOTS * (NEAR_STUB + 4UL))

unsigned long __arm2x86_cb_near(unsigned long fn, unsigned limit);
unsigned long __arm2x86_cb_near_target(unsigned long address);

#endif
