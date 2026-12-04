/* Integer endian and word-size macros, deliberately without an include guard: it is included again after any header that defines them
 * empty (FreeBSD LinuxKPI asm/byteorder.h has "#define __LITTLE_ENDIAN"). 64-bit little-endian, as on x86_64 and arm64 macOS.
 * An integer value still satisfies "#ifdef __LITTLE_ENDIAN", so the LinuxKPI headers that test it keep working. */
#undef __BITS_PER_LONG
#define __BITS_PER_LONG 64
#undef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#undef __BIG_ENDIAN
#define __BIG_ENDIAN 4321
#undef __BYTE_ORDER
#define __BYTE_ORDER __LITTLE_ENDIAN
