/*
 * tasklet.h
 * RTW89 for macOS
 *
 * Tasklets for <linux/interrupt.h>. The daemon has no softirq context: a scheduled tasklet runs on the work queue, once per
 * schedule while pending (a second schedule before it runs is absorbed, as on Linux), never concurrently with itself, and
 * not while disabled.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_TASKLET_H
#define LKPI_TASKLET_H

struct tasklet_struct {
	struct work_struct work;
	void (*callback)(struct tasklet_struct *);
	void (*func)(unsigned long);
	unsigned long data;
	int disable_count;
	int pending;
};

void tasklet_init(struct tasklet_struct *t, void (*func)(unsigned long), unsigned long data);
void tasklet_setup(struct tasklet_struct *t, void (*callback)(struct tasklet_struct *));
void tasklet_schedule(struct tasklet_struct *t);
void tasklet_kill(struct tasklet_struct *t);
void tasklet_disable_nosync(struct tasklet_struct *t);
void tasklet_disable(struct tasklet_struct *t);
void tasklet_enable(struct tasklet_struct *t);
void tasklet_unlock_wait(struct tasklet_struct *t);
#define tasklet_hi_schedule(t) tasklet_schedule(t)
#define tasklet_unlock(t) do { } while (0)
#define tasklet_trylock(t) 1
#define from_tasklet(var, t, field) container_of(t, __typeof__(*var), field)
#define DECLARE_TASKLET(name, _func, _data) struct tasklet_struct name = { .func = (_func), .data = (_data) }
#define DECLARE_TASKLET_DISABLED(name, _func, _data) struct tasklet_struct name = { .func = (_func), .data = (_data), .disable_count = 1 }
#endif
