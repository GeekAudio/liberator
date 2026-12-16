/*
 * time.h
 * RTW89 for macOS
 *
 * jiffies, ktime, delays, iopoll, timers and workqueues.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_TIME_H
#define LKPI_TIME_H
#include <lkpi/types.h>
#include <lkpi/errno.h>
#include <lkpi/sync.h>

#define HZ CONFIG_HZ
#define MSEC_PER_SEC 1000L
#define USEC_PER_MSEC 1000L
#define NSEC_PER_USEC 1000L
#define NSEC_PER_MSEC 1000000L
#define USEC_PER_SEC 1000000L
#define NSEC_PER_SEC 1000000000L
#define MAX_JIFFY_OFFSET ((LONG_MAX >> 1) - 1)

u64 lkpi_ns(void);
u64 lkpi_boot_ns(void);
u64 lkpi_real_ns(void);
/* jiffies is a real variable, not an expression macro: Linux structs declare a member named jiffies (mt76.h) and a macro that expands to
 * a call would break that declaration. The macro expands to one identifier, so a member "jiffies" and every "->jiffies" still agree.
 * lkpi_jiffies has no clock thread behind it: rt/host_time.c refreshes it on every clock read and when a sleep, spin or cpu_relax() returns. */
extern volatile unsigned long lkpi_jiffies;
void lkpi_jiffies_refresh(void);
#define jiffies lkpi_jiffies
#define jiffies_64 ((u64)(lkpi_ns() / NSEC_PER_MSEC))
static inline u64 get_jiffies_64(void) { return lkpi_ns() / NSEC_PER_MSEC; }
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m; }

#define round_jiffies_relative(j) (j)
#define round_jiffies(j) (j)
static inline unsigned long usecs_to_jiffies(unsigned int u) { return DIV_ROUND_UP(u, 1000); }
static inline unsigned long nsecs_to_jiffies(u64 n) { return (unsigned long)DIV_ROUND_UP(n, NSEC_PER_MSEC); }
static inline unsigned int jiffies_to_msecs(unsigned long j) { return (unsigned int)j; }
static inline unsigned int jiffies_to_usecs(unsigned long j) { return (unsigned int)(j * 1000); }
static inline u64 jiffies_to_nsecs(unsigned long j) { return (u64)j * NSEC_PER_MSEC; }
#define secs_to_jiffies(s) ((unsigned long)(s) * HZ)
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_before(a, b) time_after(b, a)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define time_before_eq(a, b) time_after_eq(b, a)
#define time_in_range(a, b, c) (time_after_eq(a, b) && time_before_eq(a, c))
#define time_is_before_jiffies(a) time_after(jiffies, a)
#define time_is_after_jiffies(a) time_before(jiffies, a)
#define time_is_before_eq_jiffies(a) time_after_eq(jiffies, a)
#define time_is_after_eq_jiffies(a) time_before_eq(jiffies, a)
#define time_after64 time_after
#define time_before64 time_before

static inline ktime_t ktime_get(void) { return (ktime_t)lkpi_ns(); }
static inline ktime_t ktime_get_boottime(void) { return (ktime_t)lkpi_boot_ns(); }
static inline ktime_t ktime_get_real(void) { return (ktime_t)lkpi_real_ns(); }
static inline u64 ktime_get_ns(void) { return lkpi_ns(); }
static inline u64 ktime_get_boottime_ns(void) { return lkpi_boot_ns(); }
static inline u64 ktime_get_real_ns(void) { return lkpi_real_ns(); }
static inline time64_t ktime_get_seconds(void) { return (time64_t)(lkpi_ns() / NSEC_PER_SEC); }
static inline time64_t ktime_get_real_seconds(void) { return (time64_t)(lkpi_real_ns() / NSEC_PER_SEC); }
static inline time64_t ktime_get_boottime_seconds(void) { return (time64_t)(lkpi_boot_ns() / NSEC_PER_SEC); }
#define ktime_add(a, b) ((a) + (b))
#define ktime_sub(a, b) ((a) - (b))
#define ktime_add_ns(k, n) ((k) + (ktime_t)(n))
#define ktime_add_us(k, u) ((k) + (ktime_t)(u) * NSEC_PER_USEC)
#define ktime_add_ms(k, m) ((k) + (ktime_t)(m) * NSEC_PER_MSEC)
#define ktime_compare(a, b) ((a) < (b) ? -1 : (a) > (b) ? 1 : 0)
#define ktime_after(a, b) ((a) > (b))
#define ktime_before(a, b) ((a) < (b))
#define ktime_to_ns(k) ((s64)(k))
#define ktime_to_us(k) ((s64)(k) / NSEC_PER_USEC)
#define ktime_to_ms(k) ((s64)(k) / NSEC_PER_MSEC)
#define ktime_us_delta(a, b) ktime_to_us(ktime_sub(a, b))
#define ktime_ms_delta(a, b) ktime_to_ms(ktime_sub(a, b))
#define ns_to_ktime(n) ((ktime_t)(n))
#define ms_to_ktime(m) ((ktime_t)(m) * NSEC_PER_MSEC)
#define us_to_ktime(u) ((ktime_t)(u) * NSEC_PER_USEC)
#define ktime_set(s, ns) ((ktime_t)(s) * NSEC_PER_SEC + (ns))
struct timespec64 { time64_t tv_sec; long tv_nsec; };

void lkpi_usleep(u64 us);
void lkpi_udelay(u64 us);
#define udelay(u) lkpi_udelay(u)
#define ndelay(n) lkpi_udelay(DIV_ROUND_UP((u64)(n), 1000))
#define mdelay(m) lkpi_udelay((u64)(m) * 1000)
#define msleep(m) lkpi_usleep((u64)(m) * 1000)
#define msleep_interruptible(m) ({ msleep(m); 0; })
#define ssleep(s) lkpi_usleep((u64)(s) * 1000000)
#define usleep_range(lo, hi) lkpi_usleep(lo)
#define usleep_range_state(lo, hi, st) lkpi_usleep(lo)
#define fsleep(u) lkpi_usleep(u)
static inline long schedule_timeout(long j) { lkpi_usleep((u64)j * 1000); return 0; }
#define schedule_timeout_uninterruptible schedule_timeout
#define schedule_timeout_interruptible schedule_timeout
#define cond_resched() do { } while (0)
/* schedule() is a real sleep now: lkpi/task.h */

#define read_poll_timeout(op, val, cond, sleep_us, timeout_us, sleep_before_read, args...) ({                          \
	u64 __rp_timeout_us = (timeout_us);                                                                          \
	unsigned long __rp_sleep_us = (sleep_us);                                                                    \
	ktime_t __rp_timeout = ktime_add_us(ktime_get(), __rp_timeout_us);                                           \
	int __rp_ret = 0;                                                                                            \
	if ((sleep_before_read) && __rp_sleep_us)                                                                    \
		lkpi_usleep(__rp_sleep_us);                                                                          \
	for (;;) {                                                                                                   \
		bool __rp_expired = __rp_timeout_us && ktime_compare(ktime_get(), __rp_timeout) > 0;                  \
		(val) = op(args);                                                                                    \
		if (cond)                                                                                            \
			break;                                                                                       \
		if (__rp_expired) {                                                                                  \
			__rp_ret = -ETIMEDOUT;                                                                       \
			break;                                                                                       \
		}                                                                                                    \
		if (__rp_sleep_us)                                                                                   \
			lkpi_usleep(__rp_sleep_us);                                                                  \
		cpu_relax();                                                                                         \
	}                                                                                                            \
	__rp_ret; })
#define read_poll_timeout_atomic(op, val, cond, delay_us, timeout_us, delay_before_read, args...) ({                  \
	u64 __rpa_timeout_us = (timeout_us);                                                                         \
	unsigned long __rpa_delay_us = (delay_us);                                                                   \
	ktime_t __rpa_timeout = ktime_add_us(ktime_get(), __rpa_timeout_us);                                         \
	int __rpa_ret = 0;                                                                                           \
	if ((delay_before_read) && __rpa_delay_us)                                                                   \
		lkpi_udelay(__rpa_delay_us);                                                                         \
	for (;;) {                                                                                                   \
		bool __rpa_expired = __rpa_timeout_us && ktime_compare(ktime_get(), __rpa_timeout) > 0;               \
		(val) = op(args);                                                                                    \
		if (cond)                                                                                            \
			break;                                                                                       \
		if (__rpa_expired) {                                                                                 \
			__rpa_ret = -ETIMEDOUT;                                                                      \
			break;                                                                                       \
		}                                                                                                    \
		if (__rpa_delay_us)                                                                                  \
			lkpi_udelay(__rpa_delay_us);                                                                 \
		cpu_relax();                                                                                         \
	}                                                                                                            \
	__rpa_ret; })
#define readx_poll_timeout(op, addr, val, cond, sleep_us, timeout_us) \
	read_poll_timeout(op, val, cond, sleep_us, timeout_us, false, addr)
#define readx_poll_timeout_atomic(op, addr, val, cond, delay_us, timeout_us) \
	read_poll_timeout_atomic(op, val, cond, delay_us, timeout_us, false, addr)
#define poll_timeout_us(op, cond, sleep_us, timeout_us, sleep_before_op) ({ int __pt_v; \
	read_poll_timeout((void)(op), __pt_v, cond, sleep_us, timeout_us, sleep_before_op); })

struct timer_list {
	struct list_head node;
	unsigned long expires;
	void (*function)(struct timer_list *);
	u32 flags;
	int pending;
};
void lkpi_timer_setup(struct timer_list *t, void (*fn)(struct timer_list *), unsigned int flags);
int mod_timer(struct timer_list *t, unsigned long expires);
void add_timer(struct timer_list *t);
int timer_delete(struct timer_list *t);
int timer_delete_sync(struct timer_list *t);
int timer_pending(const struct timer_list *t);
#define timer_setup(t, fn, fl) lkpi_timer_setup((t), (fn), (fl))
#define del_timer timer_delete
#define del_timer_sync timer_delete_sync
#define timer_shutdown_sync timer_delete_sync
#define from_timer(var, t, field) container_of(t, __typeof__(*var), field)
#define timer_container_of(var, t, field) container_of(t, __typeof__(*var), field)

struct workqueue_struct;
struct work_struct;
typedef void (*work_func_t)(struct work_struct *);
struct work_struct {
	struct list_head entry;
	work_func_t func;
	struct workqueue_struct *wq;
	unsigned long state;
	unsigned long gen;
};
struct delayed_work {
	struct work_struct work;
	struct timer_list timer;
	struct workqueue_struct *wq;
};
struct rcu_work { struct work_struct work; };
extern struct workqueue_struct *system_wq, *system_highpri_wq, *system_long_wq, *system_unbound_wq,
	*system_freezable_wq, *system_power_efficient_wq, *system_bh_wq, *system_percpu_wq, *system_dfl_wq;
void lkpi_init_work(struct work_struct *w, work_func_t fn);
void lkpi_init_delayed_work(struct delayed_work *d, work_func_t fn);
#define INIT_WORK(w, fn) lkpi_init_work((w), (fn))
#define INIT_DELAYED_WORK(d, fn) lkpi_init_delayed_work((d), (fn))
#define INIT_WORK_ONSTACK INIT_WORK
#define destroy_work_on_stack(w) do { } while (0)
#define DECLARE_WORK(n, fn) struct work_struct n = { .func = (fn) }
#define DECLARE_DELAYED_WORK(n, fn) struct delayed_work n = { .work = { .func = (fn) } }
#define WQ_HIGHPRI 0x10
#define WQ_MEM_RECLAIM 0x8
#define WQ_UNBOUND 0x2
#define WQ_FREEZABLE 0x4
#define WQ_SYSFS 0x40
#define WQ_PERCPU 0x100
#define __WQ_ORDERED 0x10000
struct workqueue_struct *lkpi_alloc_workqueue(const char *name, unsigned int flags, int max_active);
#define alloc_workqueue(fmt, flags, max, args...) lkpi_alloc_workqueue(fmt, flags, max)
#define alloc_ordered_workqueue(fmt, flags, args...) lkpi_alloc_workqueue(fmt, (flags) | __WQ_ORDERED, 1)
#define create_singlethread_workqueue(n) lkpi_alloc_workqueue(n, __WQ_ORDERED, 1)
void destroy_workqueue(struct workqueue_struct *wq);
void flush_workqueue(struct workqueue_struct *wq);
void drain_workqueue(struct workqueue_struct *wq);
bool queue_work(struct workqueue_struct *wq, struct work_struct *w);
bool queue_delayed_work(struct workqueue_struct *wq, struct delayed_work *d, unsigned long delay);
bool mod_delayed_work(struct workqueue_struct *wq, struct delayed_work *d, unsigned long delay);
bool cancel_work(struct work_struct *w);
bool cancel_work_sync(struct work_struct *w);
bool cancel_delayed_work(struct delayed_work *d);
bool cancel_delayed_work_sync(struct delayed_work *d);
bool flush_work(struct work_struct *w);
bool flush_delayed_work(struct delayed_work *d);
bool work_pending(const struct work_struct *w);
bool delayed_work_pending(const struct delayed_work *d);
bool work_busy(const struct work_struct *w);
#define schedule_work(w) queue_work(system_wq, (w))
#define schedule_delayed_work(d, t) queue_delayed_work(system_wq, (d), (t))
#define flush_scheduled_work() flush_workqueue(system_wq)
#define queue_work_on(cpu, wq, w) queue_work((wq), (w))
#define disable_work_sync cancel_work_sync
#define disable_delayed_work_sync cancel_delayed_work_sync
#define enable_work(w) true
#define enable_delayed_work(d) true
static inline struct delayed_work *to_delayed_work(struct work_struct *w) { return container_of(w, struct delayed_work, work); }

/* 32-bit wrap-safe comparisons */
#define time_after32(a, b) ((s32)((u32)(b) - (u32)(a)) < 0)
#define time_before32(a, b) time_after32(b, a)
#define time_after_eq32(a, b) ((s32)((u32)(a) - (u32)(b)) >= 0)
#define time_before_eq32(a, b) time_after_eq32(b, a)
#endif
