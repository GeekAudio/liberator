/* Test bed build of the kext glue (2013 Mac Pro, slot-1 D300 only); see NMX_TESTBED_D300_GFX1 in nmx_kext.cpp.
 * Kept outside xkpi/xnu: rt.sh compiles every source there, and this one must never join a normal build. */
#define NMX_TESTBED_D300_GFX1 1
#include "/opt/nullmoth/build/gpu-src/xkpi/xnu/nmx_kext.cpp"
