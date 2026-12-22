/*
 * lkpi_tasklet.c
 * RTW89 for macOS
 *
 * Tasklets on the work queue. One work item per tasklet: scheduling while it is queued is absorbed (Linux's TASKLET_STATE_SCHED), a
 * disabled tasklet keeps the request and runs it on the enable that brings the count to zero, and the work queue never runs one
 * work item twice at once, so a tasklet is not concurrent with itself.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

#include "lkpi_rt.h"

static void tasklet_run(struct work_struct *w)
{
	struct tasklet_struct *t = container_of(w, struct tasklet_struct, work);

	__atomic_store_n(&t->pending, 0, __ATOMIC_SEQ_CST);
	if (t->callback)
		t->callback(t);
	else if (t->func)
		t->func(t->data);
}

void tasklet_init(struct tasklet_struct *t, void (*func)(unsigned long), unsigned long data)
{
	t->callback = NULL;
	t->func = func;
	t->data = data;
	t->disable_count = 0;
	t->pending = 0;
	lkpi_init_work(&t->work, tasklet_run);
}

void tasklet_setup(struct tasklet_struct *t, void (*callback)(struct tasklet_struct *))
{
	t->callback = callback;
	t->func = NULL;
	t->data = 0;
	t->disable_count = 0;
	t->pending = 0;
	lkpi_init_work(&t->work, tasklet_run);
}

void tasklet_schedule(struct tasklet_struct *t)
{
	/* a statically declared tasklet has no work function yet */
	if (!t->work.func)
		lkpi_init_work(&t->work, tasklet_run);
	__atomic_store_n(&t->pending, 1, __ATOMIC_SEQ_CST);
	if (__atomic_load_n(&t->disable_count, __ATOMIC_SEQ_CST) > 0)
		return;
	queue_work(system_bh_wq, &t->work);
}

void tasklet_disable_nosync(struct tasklet_struct *t)
{
	__atomic_add_fetch(&t->disable_count, 1, __ATOMIC_SEQ_CST);
}

void tasklet_disable(struct tasklet_struct *t)
{
	tasklet_disable_nosync(t);
	if (t->work.func)
		flush_work(&t->work);
}

void tasklet_enable(struct tasklet_struct *t)
{
	if (__atomic_sub_fetch(&t->disable_count, 1, __ATOMIC_SEQ_CST) == 0 && __atomic_load_n(&t->pending, __ATOMIC_SEQ_CST))
		queue_work(system_bh_wq, &t->work);
}

void tasklet_kill(struct tasklet_struct *t)
{
	__atomic_store_n(&t->pending, 0, __ATOMIC_SEQ_CST);
	if (t->work.func)
		cancel_work_sync(&t->work);
}

void tasklet_unlock_wait(struct tasklet_struct *t)
{
	if (t->work.func)
		flush_work(&t->work);
}
