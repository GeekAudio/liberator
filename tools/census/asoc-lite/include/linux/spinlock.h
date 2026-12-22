/* ASoC-lite overlay: LinuxKPI's linux/spinlock.h defines the spinlock_irqsave guard only; Linux 7.x sources also use guard(spinlock) and
 * guard(spinlock_irq) (sound/hda, sound/soc/sof). Same DEFINE_LOCK_GUARD_1 form as LinuxKPI's own. */
#include_next <linux/spinlock.h>
#ifndef NMX_SPINLOCK_GUARDS
#define NMX_SPINLOCK_GUARDS
DEFINE_LOCK_GUARD_1(spinlock, spinlock_t, spin_lock(_T->lock), spin_unlock(_T->lock))
DEFINE_LOCK_GUARD_1(spinlock_irq, spinlock_t, spin_lock_irq(_T->lock), spin_unlock_irq(_T->lock))
/* read/write rwlock guards (Linux 7.x guard(read_lock_irqsave) and friends): same form as above on LinuxKPI's rwlock_t */
DEFINE_LOCK_GUARD_1(read_lock, rwlock_t, read_lock(_T->lock), read_unlock(_T->lock))
DEFINE_LOCK_GUARD_1(write_lock, rwlock_t, write_lock(_T->lock), write_unlock(_T->lock))
DEFINE_LOCK_GUARD_1(read_lock_irq, rwlock_t, read_lock_irq(_T->lock), read_unlock_irq(_T->lock))
DEFINE_LOCK_GUARD_1(write_lock_irq, rwlock_t, write_lock_irq(_T->lock), write_unlock_irq(_T->lock))
DEFINE_LOCK_GUARD_1(read_lock_irqsave, rwlock_t, read_lock_irqsave(_T->lock, _T->flags), read_unlock_irqrestore(_T->lock, _T->flags), unsigned long flags)
DEFINE_LOCK_GUARD_1(write_lock_irqsave, rwlock_t, write_lock_irqsave(_T->lock, _T->flags), write_unlock_irqrestore(_T->lock, _T->flags), unsigned long flags)
#endif
