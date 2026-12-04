/* ASoC-lite overlay: the FreeBSD LinuxKPI asm/byteorder.h, then the integer endian macros put back (it defines __LITTLE_ENDIAN empty). */
/* FreeBSD's <sys/endian.h> (reached from the header below) defines be16enc/be32enc/... with uint8_t and friends; if it is read before
 * <sys/types.h> those types are unknown and every one of the inline functions is an implicit-int error. Types first. */
#include <sys/types.h>
#include_next <asm/byteorder.h>
#include <nmx_endian.h>
