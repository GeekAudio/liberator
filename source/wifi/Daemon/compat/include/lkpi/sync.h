/*
 * sync.h
 * RTW89 for macOS
 *
 * Atomics, barriers, spinlocks, mutexes, RCU, completions, wait queues, cleanup guards.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_SYNC_H
#define LKPI_SYNC_H
#include <lkpi/types.h>
#include <lkpi/list.h>

#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define rmb() __atomic_thread_fence(__ATOMIC_ACQUIRE)
#define wmb() __atomic_thread_fence(__ATOMIC_RELEASE)
#define smp_mb() mb()
#define smp_rmb() rmb()
#define smp_wmb() wmb()
#define dma_rmb() rmb()
#define dma_wmb() wmb()
#define smp_mb__before_atomic() barrier()
#define smp_mb__after_atomic() barrier()
#define smp_store_release(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define smp_load_acquire(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
void lkpi_jiffies_refresh(void);
#define cpu_relax() (__builtin_ia32_pause(), lkpi_jiffies_refresh())

typedef struct { int counter; } atomic_t;
typedef struct { s64 counter; } atomic64_t;
typedef struct { long counter; } atomic_long_t;
#define ATOMIC_INIT(i) { (i) }
#define ATOMIC64_INIT(i) { (i) }
#define __LKPI_ATOMIC(pfx, t, T)                                                                                     \
	static inline T pfx##_read(const t *v) { return __atomic_load_n(&v->counter, __ATOMIC_RELAXED); }          \
	static inline void pfx##_set(t *v, T i) { __atomic_store_n(&v->counter, i, __ATOMIC_RELAXED); }            \
	static inline void pfx##_add(T i, t *v) { __atomic_fetch_add(&v->counter, i, __ATOMIC_SEQ_CST); }          \
	static inline void pfx##_sub(T i, t *v) { __atomic_fetch_sub(&v->counter, i, __ATOMIC_SEQ_CST); }          \
	static inline void pfx##_inc(t *v) { pfx##_add(1, v); }                                                    \
	static inline void pfx##_dec(t *v) { pfx##_sub(1, v); }                                                    \
	static inline T pfx##_add_return(T i, t *v) { return __atomic_add_fetch(&v->counter, i, __ATOMIC_SEQ_CST); } \
	static inline T pfx##_sub_return(T i, t *v) { return __atomic_sub_fetch(&v->counter, i, __ATOMIC_SEQ_CST); } \
	static inline T pfx##_inc_return(t *v) { return pfx##_add_return(1, v); }                                  \
	static inline T pfx##_dec_return(t *v) { return pfx##_sub_return(1, v); }                                  \
	static inline T pfx##_fetch_add(T i, t *v) { return __atomic_fetch_add(&v->counter, i, __ATOMIC_SEQ_CST); } \
	static inline T pfx##_fetch_or(T i, t *v) { return __atomic_fetch_or(&v->counter, i, __ATOMIC_SEQ_CST); }   \
	static inline void pfx##_or(T i, t *v) { __atomic_fetch_or(&v->counter, i, __ATOMIC_SEQ_CST); }             \
	static inline void pfx##_and(T i, t *v) { __atomic_fetch_and(&v->counter, i, __ATOMIC_SEQ_CST); }           \
	static inline bool pfx##_dec_and_test(t *v) { return pfx##_sub_return(1, v) == 0; }                        \
	static inline bool pfx##_inc_and_test(t *v) { return pfx##_add_return(1, v) == 0; }                        \
	static inline T pfx##_xchg(t *v, T n) { return __atomic_exchange_n(&v->counter, n, __ATOMIC_SEQ_CST); }     \
	static inline T pfx##_cmpxchg(t *v, T o, T n)                                                              \
	{ __atomic_compare_exchange_n(&v->counter, &o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return o; }   \
	static inline bool pfx##_add_unless(t *v, T a, T u)                                                        \
	{ T c = pfx##_read(v); do { if (c == u) return false; } while (!__atomic_compare_exchange_n(&v->counter, &c, \
	  c + a, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)); return true; }
__LKPI_ATOMIC(atomic, atomic_t, int)
__LKPI_ATOMIC(atomic64, atomic64_t, s64)
__LKPI_ATOMIC(atomic_long, atomic_long_t, long)
#define atomic_inc_not_zero(v) atomic_add_unless((v), 1, 0)
#define xchg(p, n) __atomic_exchange_n((p), (n), __ATOMIC_SEQ_CST)
#define cmpxchg(p, o, n) ({ __typeof__(*(p)) _cx_o = (o); \
	__atomic_compare_exchange_n((p), &_cx_o, (n), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); _cx_o; })

typedef struct { atomic_t refs; } refcount_t;
#define REFCOUNT_INIT(n) { .refs = ATOMIC_INIT(n) }
static inline void refcount_set(refcount_t *r, int n) { atomic_set(&r->refs, n); }
static inline unsigned int refcount_read(const refcount_t *r) { return (unsigned int)atomic_read(&r->refs); }
static inline void refcount_inc(refcount_t *r) { atomic_inc(&r->refs); }
static inline bool refcount_dec_and_test(refcount_t *r) { return atomic_dec_and_test(&r->refs); }

static inline bool refcount_inc_not_zero(refcount_t *r) { return atomic_inc_not_zero(&r->refs); }

struct lkpi_lock { u64 opaque[9]; const char *name; volatile void *owner; };
typedef struct { struct lkpi_lock l; } spinlock_t;
typedef struct { struct lkpi_lock l; } raw_spinlock_t;
struct mutex { struct lkpi_lock l; };
typedef struct { u64 opaque[25]; const char *name; } rwlock_t;
struct lock_class_key { int unused; };
void lkpi_lock_init(struct lkpi_lock *l, const char *name);
void lkpi_lock_destroy(struct lkpi_lock *l);
void lkpi_lock(struct lkpi_lock *l);
void lkpi_unlock(struct lkpi_lock *l);
int lkpi_trylock(struct lkpi_lock *l);
bool lkpi_lock_held(const struct lkpi_lock *l);

#define __SPIN_LOCK_UNLOCKED(n) { .l = { .name = #n } }
#define DEFINE_SPINLOCK(n) spinlock_t n = __SPIN_LOCK_UNLOCKED(n)
#define DEFINE_MUTEX(n) struct mutex n = { .l = { .name = #n } }
#define spin_lock_init(s) lkpi_lock_init(&(s)->l, #s)
#define raw_spin_lock_init(s) lkpi_lock_init(&(s)->l, #s)
#define spin_lock(s) lkpi_lock(&(s)->l)
#define spin_unlock(s) lkpi_unlock(&(s)->l)
#define spin_trylock(s) lkpi_trylock(&(s)->l)
#define spin_lock_bh spin_lock
#define spin_unlock_bh spin_unlock
#define spin_lock_irq spin_lock
#define spin_unlock_irq spin_unlock
#define spin_lock_irqsave(s, f) do { (f) = 0; spin_lock(s); } while (0)
#define spin_unlock_irqrestore(s, f) do { (void)(f); spin_unlock(s); } while (0)
#define spin_is_locked(s) lkpi_lock_held(&(s)->l)
#define raw_spin_lock spin_lock
#define raw_spin_unlock spin_unlock
#define raw_spin_lock_irqsave spin_lock_irqsave
#define raw_spin_unlock_irqrestore spin_unlock_irqrestore
#define mutex_init(m) lkpi_lock_init(&(m)->l, #m)
#define mutex_destroy(m) lkpi_lock_destroy(&(m)->l)
#define mutex_lock(m) lkpi_lock(&(m)->l)
#define mutex_lock_nested(m, sub) lkpi_lock(&(m)->l)
#define mutex_unlock(m) lkpi_unlock(&(m)->l)
#define mutex_trylock(m) lkpi_trylock(&(m)->l)
#define mutex_is_locked(m) lkpi_lock_held(&(m)->l)
static inline int mutex_lock_interruptible(struct mutex *m) { mutex_lock(m); return 0; }
void lkpi_rwlock_init(rwlock_t *l, const char *name);
void lkpi_read_lock(rwlock_t *l);
void lkpi_read_unlock(rwlock_t *l);
void lkpi_write_lock(rwlock_t *l);
void lkpi_write_unlock(rwlock_t *l);
#define rwlock_init(l) lkpi_rwlock_init((l), #l)
#define read_lock(l) lkpi_read_lock(l)
#define read_unlock(l) lkpi_read_unlock(l)
#define write_lock(l) lkpi_write_lock(l)
#define write_unlock(l) lkpi_write_unlock(l)
#define read_lock_bh read_lock
#define read_unlock_bh read_unlock
#define write_lock_bh write_lock
#define write_unlock_bh write_unlock
#define write_lock_irqsave(l, f) do { (f) = 0; write_lock(l); } while (0)
#define write_unlock_irqrestore(l, f) do { (void)(f); write_unlock(l); } while (0)

void lkpi_lockdep_fail(const char *what, const char *file, int line);
#define lockdep_assert_held(p) do { if (!lkpi_lock_held(&(p)->l)) lkpi_lockdep_fail(#p, __FILE__, __LINE__); } while (0)
#define lockdep_assert_not_held(p) do { } while (0)
#define lockdep_assert_held_once lockdep_assert_held
#define lockdep_assert_irqs_disabled() do { } while (0)
#define lockdep_assert_in_softirq() do { } while (0)
#define lockdep_is_held(p) lkpi_lock_held(&(p)->l)
#define lockdep_set_class(l, k) do { } while (0)
#define lockdep_register_key(k) do { } while (0)
#define lockdep_unregister_key(k) do { } while (0)
#define might_sleep() do { } while (0)
#define might_sleep_if(c) do { } while (0)
#define in_interrupt() 0
#define in_softirq() 0
#define in_irq() 0
#define in_atomic() 0
#define irqs_disabled() 0
#define local_bh_disable() do { } while (0)
#define local_bh_enable() do { } while (0)
#define local_irq_save(f) do { (f) = 0; } while (0)
#define local_irq_restore(f) do { (void)(f); } while (0)
#define local_irq_disable() do { } while (0)
#define local_irq_enable() do { } while (0)
#define preempt_disable() do { } while (0)
#define preempt_enable() do { } while (0)
#define rcu_read_lock_bh rcu_read_lock
#define rcu_read_unlock_bh rcu_read_unlock

struct rcu_head { struct rcu_head *next; void (*func)(struct rcu_head *); };
typedef void (*rcu_callback_t)(struct rcu_head *);
void rcu_read_lock(void);
void rcu_read_unlock(void);
bool rcu_read_lock_held(void);
void synchronize_rcu(void);
void call_rcu(struct rcu_head *h, rcu_callback_t fn);
void lkpi_kfree_rcu(void *obj, struct rcu_head *h);
void rcu_barrier(void);
#define synchronize_net() synchronize_rcu()
#define kfree_rcu(ptr, field) lkpi_kfree_rcu((ptr), &(ptr)->field)
#define rcu_dereference(p) READ_ONCE(p)
#define rcu_dereference_bh(p) READ_ONCE(p)
#define rcu_dereference_raw(p) READ_ONCE(p)
#define rcu_dereference_check(p, c) READ_ONCE(p)
#define rcu_dereference_protected(p, c) (p)
#define rcu_access_pointer(p) READ_ONCE(p)
#define rcu_assign_pointer(p, v) __atomic_store_n(&(p), (v), __ATOMIC_RELEASE)
#define RCU_INIT_POINTER(p, v) WRITE_ONCE(p, v)
#define rcu_replace_pointer(p, v, c) ({ __typeof__(p) _rr_o = (p); rcu_assign_pointer(p, v); _rr_o; })

struct lkpi_waitq { u64 opaque[8]; u64 cond[6]; u64 gen; u64 magic; };
typedef struct { struct lkpi_waitq q; } wait_queue_head_t;
struct completion { unsigned int done; struct lkpi_waitq q; };
void lkpi_waitq_init(struct lkpi_waitq *q);
void lkpi_waitq_wake(struct lkpi_waitq *q);
u64 lkpi_waitq_gen(struct lkpi_waitq *q);
long lkpi_waitq_wait(struct lkpi_waitq *q, u64 gen, long timeout_jiffies);
#define init_waitqueue_head(w) lkpi_waitq_init(&(w)->q)
#define DECLARE_WAIT_QUEUE_HEAD(n) wait_queue_head_t n = { }
#define wake_up(w) lkpi_waitq_wake(&(w)->q)
#define wake_up_all(w) lkpi_waitq_wake(&(w)->q)
#define wake_up_interruptible(w) lkpi_waitq_wake(&(w)->q)
#define MAX_SCHEDULE_TIMEOUT LONG_MAX

#define wait_event_timeout(w, cond, timeout) ({ long _we_left = (timeout); \
	for (;;) { u64 _we_g = lkpi_waitq_gen(&(w).q); if (cond) { if (!_we_left) _we_left = 1; break; } \
	           if (!_we_left) break; _we_left = lkpi_waitq_wait(&(w).q, _we_g, _we_left); if (!_we_left && (cond)) { _we_left = 1; break; } } \
	_we_left; })
#define wait_event(w, cond) do { (void)wait_event_timeout(w, cond, MAX_SCHEDULE_TIMEOUT); } while (0)
#define wait_event_interruptible_timeout wait_event_timeout
#define DECLARE_COMPLETION_ONSTACK(n) struct completion n = { }
void init_completion(struct completion *c);
void reinit_completion(struct completion *c);
void complete(struct completion *c);
void complete_all(struct completion *c);
bool completion_done(struct completion *c);
bool try_wait_for_completion(struct completion *c);
unsigned long wait_for_completion_timeout(struct completion *c, unsigned long timeout);
void wait_for_completion(struct completion *c);
#define wait_for_completion_interruptible_timeout(c, t) ((long)wait_for_completion_timeout(c, t))
#define wait_for_completion_killable_timeout(c, t) ((long)wait_for_completion_timeout(c, t))

#define DEFINE_FREE(name, type, freefn) \
	static inline void __free_##name(void *p) { type _T = *(type *)p; freefn; }
#define __free(name) __attribute__((__cleanup__(__free_##name)))
#define no_free_ptr(p) ({ __typeof__(p) _nf_p = (p); (p) = NULL; _nf_p; })
#define return_ptr(p) return no_free_ptr(p)
#define __LKPI_GUARD(name, type, lockfn, unlockfn)                                                                   \
	typedef struct { type lock; int armed; } class_##name##_t;                                                  \
	static inline void class_##name##_destructor(class_##name##_t *g) { if (g->armed) { unlockfn; } }            \
	static inline class_##name##_t class_##name##_constructor(type l) { class_##name##_t g = { l, 1 }; lockfn; return g; }
#define __LKPI_GUARD0(name, lockfn, unlockfn)                                                                        \
	typedef struct { int armed; } class_##name##_t;                                                             \
	static inline void class_##name##_destructor(class_##name##_t *g) { if (g->armed) { unlockfn; } }            \
	static inline class_##name##_t class_##name##_constructor(void) { class_##name##_t g = { 1 }; lockfn; return g; }
__LKPI_GUARD(mutex, struct mutex *, mutex_lock(g.lock), mutex_unlock(g->lock))
__LKPI_GUARD(spinlock, spinlock_t *, spin_lock(g.lock), spin_unlock(g->lock))
__LKPI_GUARD(spinlock_bh, spinlock_t *, spin_lock(g.lock), spin_unlock(g->lock))
__LKPI_GUARD(spinlock_irq, spinlock_t *, spin_lock(g.lock), spin_unlock(g->lock))
__LKPI_GUARD(spinlock_irqsave, spinlock_t *, spin_lock(g.lock), spin_unlock(g->lock))
__LKPI_GUARD0(rcu, rcu_read_lock(), rcu_read_unlock())
#define guard(name) class_##name##_t __UNIQUE_ID(guard) __attribute__((__cleanup__(class_##name##_destructor))) = \
	class_##name##_constructor

#define __lkpi_scoped_guard(name, id, done, ...)                                                                      \
	for (class_##name##_t id __attribute__((__cleanup__(class_##name##_destructor))) =                           \
	     class_##name##_constructor(__VA_ARGS__), *done = NULL; !done; done = (class_##name##_t *)1)
#define scoped_guard(name, ...) __lkpi_scoped_guard(name, __UNIQUE_ID(scope), __UNIQUE_ID(done), __VA_ARGS__)
#endif
