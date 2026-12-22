/* ASoC-lite overlay: LinuxKPI has no linux/uio.h. sound/core/pcm_lib.c and compress code keep a "struct iov_iter" and a "struct kvec" on the stack, so
 * both are complete here; struct iovec comes from the system header. The copy_*_iter / import_ubuf / iov_iter_kvec calls are only declared
 * (nmx_kapi.h): a real runtime has to provide them. */
#ifndef NMX_LINUX_UIO_H
#define NMX_LINUX_UIO_H
#include <sys/types.h>
#include <sys/uio.h>
struct kvec { void *iov_base; unsigned long iov_len; };
enum { ITER_DEST = 0, ITER_SOURCE = 1 };
struct iov_iter {
	unsigned char iter_type;
	unsigned char data_source;
	unsigned long iov_offset;
	unsigned long count;
	const struct kvec *kvec;
	unsigned long nr_segs;
};
#endif
