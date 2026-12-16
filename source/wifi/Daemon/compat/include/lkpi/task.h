/*
 * task.h
 * RTW89 for macOS
 *
 * Kernel threads for <linux/kthread.h> and <linux/sched.h>: struct task_struct is opaque (drivers only hold and pass the pointer),
 * kthread_run starts a host thread, schedule() sleeps the calling task until wake_up_process() or kthread_stop(). A wakeup that
 * arrives before schedule() is kept, so the usual "set state, test, schedule" loop cannot lose it; a spurious return is allowed, as
 * on Linux.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_TASK_H
#define LKPI_TASK_H

struct task_struct;

#define TASK_RUNNING		0x0000
#define TASK_INTERRUPTIBLE	0x0001
#define TASK_UNINTERRUPTIBLE	0x0002
#define TASK_IDLE		0x0402

struct task_struct *lkpi_kthread_run(int (*fn)(void *), void *data, const char *name);
#define kthread_create(fn, data, namefmt, ...) lkpi_kthread_run((fn), (data), (namefmt))
#define kthread_run(fn, data, namefmt, ...) lkpi_kthread_run((fn), (data), (namefmt))
int kthread_stop(struct task_struct *t);
bool kthread_should_stop(void);
/* park: kthread_park() returns once the thread is blocked inside kthread_parkme(); kthread_unpark() lets it go. A thread that has
 * already exited returns -ENOSYS from kthread_park, as on Linux. */
int kthread_park(struct task_struct *t);
void kthread_unpark(struct task_struct *t);
bool kthread_should_park(void);
void kthread_parkme(void);
int wake_up_process(struct task_struct *t);
void lkpi_set_current_state(int state);
void schedule(void);
struct task_struct *lkpi_current(void);
#define current lkpi_current()
#define set_current_state(s) lkpi_set_current_state(s)
#define __set_current_state(s) lkpi_set_current_state(s)
#define sched_set_fifo_low(t) do { (void)(t); } while (0)
#define sched_set_fifo(t) do { (void)(t); } while (0)
#define sched_set_normal(t, n) do { (void)(t); (void)(n); } while (0)
#define set_user_nice(t, n) do { (void)(t); (void)(n); } while (0)
#define kthread_bind(t, cpu) do { (void)(t); (void)(cpu); } while (0)
#define cond_resched() do { } while (0)
#define signal_pending(t) 0
#endif
