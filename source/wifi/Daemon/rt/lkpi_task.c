/*
 * lkpi_task.c
 * RTW89 for macOS
 *
 * Kernel threads on host threads. A task is a mutex, a condition and three flags; schedule() waits on the condition until the wake
 * flag is set, the flag is consumed on return. kthread_stop() sets the stop flag, wakes the task, joins the thread and returns the
 * thread function's result, then frees the task.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

struct task_struct {
	uint64_t mu[LKPI_HOST_MUTEX_WORDS];
	uint64_t cv[LKPI_HOST_COND_WORDS];
	uint64_t handle;
	int wake;
	int stop;
	int park;      /* kthread_park() asked the thread to stop at its next parking point */
	int parked;    /* the thread is inside kthread_parkme() */
	int done;      /* the thread function has returned */
	int state;
	int exit_code;
	int is_thread;
	int (*fn)(void *);
	void *data;
};

static __thread struct task_struct *tls_current;

static struct task_struct *task_new(void)
{
	struct task_struct *t = kzalloc(sizeof(*t), GFP_KERNEL);

	if (!t)
		return NULL;
	lkpi_host_mutex_init(t->mu);
	lkpi_host_cond_init(t->cv);
	return t;
}

struct task_struct *lkpi_current(void)
{
	/* a thread the daemon started itself has no task until it asks: give it one, never freed (one per such thread) */
	if (!tls_current)
		tls_current = task_new();
	return tls_current;
}

static void *thread_main(void *arg)
{
	struct task_struct *t = arg;

	tls_current = t;
	t->exit_code = t->fn(t->data);
	lkpi_host_mutex_lock(t->mu);
	t->done = 1;
	lkpi_host_cond_broadcast(t->cv);      /* a kthread_park() waiting on a thread that just ended must not wait forever */
	lkpi_host_mutex_unlock(t->mu);
	return NULL;
}

struct task_struct *lkpi_kthread_run(int (*fn)(void *), void *data, const char *name)
{
	struct task_struct *t = task_new();

	if (!t)
		return ERR_PTR(-ENOMEM);
	t->fn = fn;
	t->data = data;
	t->is_thread = 1;
	if (lkpi_host_thread_start(thread_main, t, name, &t->handle) != 0) {
		kfree(t);
		return ERR_PTR(-ENOMEM);
	}
	return t;
}

bool kthread_should_stop(void)
{
	struct task_struct *t = lkpi_current();
	bool stop;

	if (!t)
		return false;
	lkpi_host_mutex_lock(t->mu);
	stop = t->stop != 0;
	lkpi_host_mutex_unlock(t->mu);
	return stop;
}

bool kthread_should_park(void)
{
	struct task_struct *t = lkpi_current();
	bool park;

	if (!t)
		return false;
	lkpi_host_mutex_lock(t->mu);
	park = t->park != 0;
	lkpi_host_mutex_unlock(t->mu);
	return park;
}

void kthread_parkme(void)
{
	struct task_struct *t = lkpi_current();

	if (!t)
		return;
	lkpi_host_mutex_lock(t->mu);
	while (t->park && !t->stop) {
		t->parked = 1;
		lkpi_host_cond_broadcast(t->cv);
		lkpi_host_cond_wait(t->cv, t->mu, 0);
	}
	t->parked = 0;
	lkpi_host_cond_broadcast(t->cv);
	lkpi_host_mutex_unlock(t->mu);
}

int kthread_park(struct task_struct *t)
{
	if (!t || !t->is_thread)
		return -EINVAL;
	lkpi_host_mutex_lock(t->mu);
	if (t->done) {
		lkpi_host_mutex_unlock(t->mu);
		return -ENOSYS;
	}
	t->park = 1;
	t->wake = 1;
	lkpi_host_cond_broadcast(t->cv);
	while (!t->parked && !t->done)
		lkpi_host_cond_wait(t->cv, t->mu, 0);
	lkpi_host_mutex_unlock(t->mu);
	return 0;
}

void kthread_unpark(struct task_struct *t)
{
	if (!t || !t->is_thread)
		return;
	lkpi_host_mutex_lock(t->mu);
	t->park = 0;
	t->wake = 1;
	lkpi_host_cond_broadcast(t->cv);
	lkpi_host_mutex_unlock(t->mu);
}

int wake_up_process(struct task_struct *t)
{
	if (!t)
		return 0;
	lkpi_host_mutex_lock(t->mu);
	t->wake = 1;
	lkpi_host_cond_broadcast(t->cv);
	lkpi_host_mutex_unlock(t->mu);
	return 1;
}

void lkpi_set_current_state(int state)
{
	struct task_struct *t = lkpi_current();

	if (t)
		t->state = state;
}

void schedule(void)
{
	struct task_struct *t = lkpi_current();

	if (!t)
		return;
	lkpi_host_mutex_lock(t->mu);
	/* a RUNNING task that calls schedule() is only yielding: return at once, as Linux does, and keep a pending wakeup */
	if (t->state == TASK_RUNNING) {
		lkpi_host_mutex_unlock(t->mu);
		return;
	}
	while (!t->wake && !t->stop)
		lkpi_host_cond_wait(t->cv, t->mu, 0);
	t->wake = 0;
	t->state = TASK_RUNNING;
	lkpi_host_mutex_unlock(t->mu);
}

int kthread_stop(struct task_struct *t)
{
	int rc;

	if (!t || !t->is_thread)
		return -EINVAL;
	lkpi_host_mutex_lock(t->mu);
	t->stop = 1;
	t->park = 0;      /* as on Linux, stopping a parked thread unparks it first, or it would loop at its park test */
	t->wake = 1;
	lkpi_host_cond_broadcast(t->cv);
	lkpi_host_mutex_unlock(t->mu);
	lkpi_host_thread_join(t->handle);
	rc = t->exit_code;
	lkpi_host_cond_destroy(t->cv);
	lkpi_host_mutex_destroy(t->mu);
	kfree(t);
	return rc;
}
