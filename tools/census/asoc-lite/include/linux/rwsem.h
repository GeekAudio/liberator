/* ASoC-lite overlay: LinuxKPI's linux/rwsem.h, then Linux 7.x's rwsem guards (guard(rwsem_read), guard(rwsem_write)) on its struct rw_semaphore. */
#include_next <linux/rwsem.h>
#include <linux/cleanup.h>
#ifndef NMX_RWSEM_GUARDS
#define NMX_RWSEM_GUARDS
DEFINE_LOCK_GUARD_1(rwsem_read, struct rw_semaphore, down_read(_T->lock), up_read(_T->lock))
DEFINE_LOCK_GUARD_1(rwsem_write, struct rw_semaphore, down_write(_T->lock), up_write(_T->lock))
#endif
