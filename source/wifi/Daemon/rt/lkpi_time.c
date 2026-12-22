/*
 * lkpi_time.c
 * RTW89 for macOS
 *
 * Clocks, delays, the timer wheel and the workqueues.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

u64 lkpi_ns(void) { return lkpi_host_mono_ns(); }

u64 lkpi_boot_ns(void) { return lkpi_host_boot_ns(); }
u64 lkpi_real_ns(void) { return lkpi_host_real_ns(); }

void lkpi_usleep(u64 us)
{
	lkpi_host_sleep_ns(us * 1000ull);
}

void lkpi_udelay(u64 us)
{

	if (us == 0)
		return;
	if (us > 2000) {
		lkpi_host_sleep_ns(us * 1000ull);
		return;
	}
	lkpi_host_spin_ns(us * 1000ull);
}

static struct list_head timers = { &timers, &timers };
static struct lkpi_lock timer_lock;
static struct lkpi_waitq timer_wake;
static struct lkpi_waitq timer_idle;
static struct timer_list *timer_running;
static u64 timer_running_thread;
static unsigned timer_fired_count;
static int timer_run;
static uint64_t timer_handle;

static bool expired(unsigned long now, unsigned long expires)
{
	return (long)(now - expires) >= 0;
}

void lkpi_timer_setup(struct timer_list *t, void (*fn)(struct timer_list *), unsigned int flags)
{
	INIT_LIST_HEAD(&t->node);
	t->function = fn;
	t->flags = flags;
	t->expires = 0;
	t->pending = 0;
}

static int timer_arm(struct timer_list *t, unsigned long expires)
{
	int was;

	if (!t->function) {
		lkpi_warn(__FILE__, __LINE__, "arming a timer with no function", "timer at %p", (void *)t);
		return 0;
	}
	lkpi_lock(&timer_lock);
	was = t->pending;
	t->expires = expires;
	if (!was) {
		list_add_tail(&t->node, &timers);
		t->pending = 1;
	}
	lkpi_unlock(&timer_lock);
	lkpi_waitq_wake(&timer_wake);
	return was;
}

int mod_timer(struct timer_list *t, unsigned long expires)
{
	return timer_arm(t, expires);
}

void add_timer(struct timer_list *t)
{
	timer_arm(t, t->expires);
}

int timer_delete(struct timer_list *t)
{
	int was;

	lkpi_lock(&timer_lock);
	was = t->pending;
	if (was) {
		list_del_init(&t->node);
		t->pending = 0;
	}
	lkpi_unlock(&timer_lock);
	return was;
}

int timer_delete_sync(struct timer_list *t)
{
	int was = timer_delete(t);
	u64 self = lkpi_host_self();

	for (;;) {
		u64 gen = lkpi_waitq_gen(&timer_idle);
		bool busy;

		lkpi_lock(&timer_lock);
		busy = timer_running == t;
		if (busy && timer_running_thread == self) {

			lkpi_unlock(&timer_lock);
			lkpi_warn(__FILE__, __LINE__, "timer_delete_sync from its own callback",
				  "timer at %p — not waiting", (void *)t);
			return was;
		}
		lkpi_unlock(&timer_lock);
		if (!busy)
			return was;
		lkpi_waitq_wait(&timer_idle, gen, 100);
	}
}

int timer_pending(const struct timer_list *t)
{
	return t->pending;
}

unsigned lkpi_timer_fired(void)
{
	return __atomic_load_n(&timer_fired_count, __ATOMIC_RELAXED);
}

static void *timer_thread(void *arg)
{
	(void)arg;
	while (__atomic_load_n(&timer_run, __ATOMIC_ACQUIRE)) {
		unsigned long now = (unsigned long)(lkpi_host_mono_ns() / NSEC_PER_MSEC);
		struct timer_list *fire = NULL;
		unsigned long soonest = 0;
		bool have_soonest = false;
		u64 gen = lkpi_waitq_gen(&timer_wake);

		lkpi_lock(&timer_lock);
		{
			struct timer_list *t, *n;

			list_for_each_entry_safe(t, n, &timers, node) {
				if (expired(now, t->expires)) {

					list_del_init(&t->node);
					t->pending = 0;
					fire = t;
					break;
				}
				if (!have_soonest || (long)(t->expires - soonest) < 0) {
					soonest = t->expires;
					have_soonest = true;
				}
			}
			if (fire) {
				timer_running = fire;
				timer_running_thread = lkpi_host_self();
			}
		}
		lkpi_unlock(&timer_lock);

		if (fire) {
			fire->function(fire);
			__atomic_fetch_add(&timer_fired_count, 1, __ATOMIC_RELAXED);
			lkpi_lock(&timer_lock);
			timer_running = NULL;
			timer_running_thread = 0;
			lkpi_unlock(&timer_lock);
			lkpi_waitq_wake(&timer_idle);
			continue;
		}

		{
			long ms = 50;

			if (have_soonest) {
				long d = (long)(soonest - now);

				if (d < 0)
					d = 0;
				if (d < ms)
					ms = d;
			}
			lkpi_waitq_wait(&timer_wake, gen, ms ? ms : 1);
		}
	}
	return NULL;
}

#define WQ_MAX_WORKERS 4
#define WORK_PENDING_BIT 0
#define WORK_RUNNING_BIT 1

struct workqueue_struct {
	char name[24];
	unsigned int flags;
	int nworkers;
	int run;
	struct list_head items;
	struct lkpi_lock lock;
	struct lkpi_waitq wake;
	struct lkpi_waitq idle;
	uint64_t threads[WQ_MAX_WORKERS];

	uint64_t tids[WQ_MAX_WORKERS];
	struct work_struct *running[WQ_MAX_WORKERS];
	unsigned busy;
	int is_system;
};

struct workqueue_struct *system_wq, *system_highpri_wq, *system_long_wq, *system_unbound_wq,
	*system_freezable_wq, *system_power_efficient_wq, *system_bh_wq, *system_percpu_wq, *system_dfl_wq;

static unsigned wq_ran_count;

unsigned lkpi_wq_ran(void)
{
	return __atomic_load_n(&wq_ran_count, __ATOMIC_RELAXED);
}

void lkpi_init_work(struct work_struct *w, work_func_t fn)
{
	INIT_LIST_HEAD(&w->entry);
	w->func = fn;
	w->wq = NULL;
	w->state = 0;
	w->gen = 0;
}

static void delayed_work_timer_fn(struct timer_list *t)
{
	struct delayed_work *d = container_of(t, struct delayed_work, timer);

	if (d->wq)
		queue_work(d->wq, &d->work);
	else
		lkpi_warn(__FILE__, __LINE__, "delayed work fired with no workqueue", "work at %p", (void *)&d->work);
}

void lkpi_init_delayed_work(struct delayed_work *d, work_func_t fn)
{
	lkpi_init_work(&d->work, fn);
	lkpi_timer_setup(&d->timer, delayed_work_timer_fn, 0);
	d->wq = NULL;
}

bool work_pending(const struct work_struct *w)
{
	return (__atomic_load_n(&w->state, __ATOMIC_ACQUIRE) & (1ul << WORK_PENDING_BIT)) != 0;
}

bool work_busy(const struct work_struct *w)
{
	unsigned long s = __atomic_load_n(&w->state, __ATOMIC_ACQUIRE);

	return (s & ((1ul << WORK_PENDING_BIT) | (1ul << WORK_RUNNING_BIT))) != 0;
}

bool delayed_work_pending(const struct delayed_work *d)
{
	return work_pending(&d->work) || d->timer.pending;
}

static void *wq_worker(void *arg);

struct workqueue_struct *lkpi_alloc_workqueue(const char *name, unsigned int flags, int max_active)
{
	struct workqueue_struct *wq = kzalloc(sizeof(*wq), GFP_KERNEL);
	int want;

	if (!wq)
		return NULL;
	lkpi_snprintf(wq->name, sizeof(wq->name), "%s", name ? name : "rtw89-wq");
	wq->flags = flags;
	INIT_LIST_HEAD(&wq->items);
	lkpi_lock_init(&wq->lock, "wq");
	lkpi_waitq_init(&wq->wake);
	lkpi_waitq_init(&wq->idle);

	want = (flags & __WQ_ORDERED) ? 1 : WQ_MAX_WORKERS;
	if (max_active > 0 && max_active < want)
		want = max_active;
	wq->run = 1;
	for (int i = 0; i < want; i++) {
		char tn[32];

		lkpi_snprintf(tn, sizeof(tn), "%s/%d", wq->name, i);
		if (lkpi_host_thread_start(wq_worker, wq, tn, &wq->threads[i]) != 0) {

			if (i == 0) {
				wq->run = 0;
				lkpi_lock_destroy(&wq->lock);
				kfree(wq);
				printk(KERN_ERR "wq: %s could not start a worker thread\n", name ? name : "?");
				return NULL;
			}
			printk(KERN_WARNING "wq: %s started %d of %d workers\n", wq->name, i, want);
			break;
		}
		wq->nworkers = i + 1;
	}
	return wq;
}

bool queue_work(struct workqueue_struct *wq, struct work_struct *w)
{
	unsigned long bit = 1ul << WORK_PENDING_BIT;

	if (!wq) {

		lkpi_warn(__FILE__, __LINE__, "queue_work on a NULL workqueue",
			  "work func %p dropped — lkpi_wq_boot() has not run", (void *)(uintptr_t)w->func);
		return false;
	}
	lkpi_lock(&wq->lock);
	if (__atomic_load_n(&w->state, __ATOMIC_RELAXED) & bit) {
		lkpi_unlock(&wq->lock);
		return false;
	}
	__atomic_fetch_or(&w->state, bit, __ATOMIC_RELEASE);
	w->wq = wq;
	list_add_tail(&w->entry, &wq->items);
	lkpi_unlock(&wq->lock);
	lkpi_waitq_wake(&wq->wake);
	return true;
}

bool queue_delayed_work(struct workqueue_struct *wq, struct delayed_work *d, unsigned long delay)
{
	if (!wq)
		return queue_work(wq, &d->work);
	if (delayed_work_pending(d))
		return false;
	if (delay == 0)
		return queue_work(wq, &d->work);
	d->wq = wq;
	mod_timer(&d->timer, (unsigned long)(lkpi_host_mono_ns() / NSEC_PER_MSEC) + delay);
	return true;
}

bool mod_delayed_work(struct workqueue_struct *wq, struct delayed_work *d, unsigned long delay)
{

	timer_delete(&d->timer);
	if (!wq)
		return queue_work(wq, &d->work);
	if (delay == 0) {
		d->wq = wq;
		return queue_work(wq, &d->work);
	}
	d->wq = wq;
	mod_timer(&d->timer, (unsigned long)(lkpi_host_mono_ns() / NSEC_PER_MSEC) + delay);
	return true;
}

bool cancel_work(struct work_struct *w)
{
	struct workqueue_struct *wq;
	unsigned long bit = 1ul << WORK_PENDING_BIT;
	bool was = false;

	wq = w->wq;
	if (!wq)
		return false;
	lkpi_lock(&wq->lock);
	if (__atomic_load_n(&w->state, __ATOMIC_RELAXED) & bit) {
		list_del_init(&w->entry);
		__atomic_fetch_and(&w->state, ~bit, __ATOMIC_RELEASE);
		was = true;
	}
	lkpi_unlock(&wq->lock);
	return was;
}

static void wait_work_quiet(struct work_struct *w)
{
	struct workqueue_struct *wq = w->wq;
	u64 self = lkpi_host_self();

	if (!wq)
		return;
	for (;;) {
		u64 gen = lkpi_waitq_gen(&wq->idle);
		bool busy = false;
		bool mine = false;

		lkpi_lock(&wq->lock);
		if (__atomic_load_n(&w->state, __ATOMIC_RELAXED) &
		    ((1ul << WORK_PENDING_BIT) | (1ul << WORK_RUNNING_BIT)))
			busy = true;
		for (int i = 0; i < wq->nworkers; i++)
			if (wq->running[i] == w && wq->tids[i] == self)
				mine = true;
		lkpi_unlock(&wq->lock);
		if (!busy)
			return;
		if (mine) {
			lkpi_warn(__FILE__, __LINE__, "flush/cancel_sync from inside the work itself",
				  "work func %p — not waiting", (void *)(uintptr_t)w->func);
			return;
		}
		lkpi_waitq_wait(&wq->idle, gen, 100);
	}
}

bool cancel_work_sync(struct work_struct *w)
{
	bool was = cancel_work(w);

	wait_work_quiet(w);
	return was;
}

bool cancel_delayed_work(struct delayed_work *d)
{
	int t = timer_delete(&d->timer);
	bool q = cancel_work(&d->work);

	return t != 0 || q;
}

bool cancel_delayed_work_sync(struct delayed_work *d)
{
	int t = timer_delete_sync(&d->timer);
	bool q = cancel_work_sync(&d->work);

	return t != 0 || q;
}

bool flush_work(struct work_struct *w)
{
	bool busy = work_busy(w);

	wait_work_quiet(w);
	return busy;
}

bool flush_delayed_work(struct delayed_work *d)
{

	if (timer_delete(&d->timer) && d->wq)
		queue_work(d->wq, &d->work);
	return flush_work(&d->work);
}

void flush_workqueue(struct workqueue_struct *wq)
{
	if (!wq)
		return;
	for (;;) {
		u64 gen = lkpi_waitq_gen(&wq->idle);
		bool quiet;
		bool mine = false;
		u64 self = lkpi_host_self();

		lkpi_lock(&wq->lock);
		quiet = list_empty(&wq->items) && wq->busy == 0;
		for (int i = 0; i < wq->nworkers; i++)
			if (wq->tids[i] == self)
				mine = true;
		lkpi_unlock(&wq->lock);
		if (quiet)
			return;
		if (mine) {
			lkpi_warn(__FILE__, __LINE__, "flush_workqueue from one of its own workers",
				  "wq %s — not waiting", wq->name);
			return;
		}
		lkpi_waitq_wait(&wq->idle, gen, 100);
	}
}

void drain_workqueue(struct workqueue_struct *wq)
{

	flush_workqueue(wq);
	flush_workqueue(wq);
}

void destroy_workqueue(struct workqueue_struct *wq)
{
	if (!wq)
		return;
	if (wq->is_system) {
		lkpi_warn(__FILE__, __LINE__, "destroy_workqueue on a system queue", "wq %s — refused", wq->name);
		return;
	}
	drain_workqueue(wq);
	__atomic_store_n(&wq->run, 0, __ATOMIC_RELEASE);
	lkpi_waitq_wake(&wq->wake);
	for (int i = 0; i < wq->nworkers; i++)
		lkpi_host_thread_join(wq->threads[i]);
	lkpi_lock_destroy(&wq->lock);
	kfree(wq);
}

static void *wq_worker(void *arg)
{
	struct workqueue_struct *wq = (struct workqueue_struct *)arg;
	u64 self = lkpi_host_self();
	int slot = -1;

	lkpi_lock(&wq->lock);
	for (int i = 0; i < WQ_MAX_WORKERS; i++)
		if (wq->tids[i] == 0) {
			wq->tids[i] = self;
			slot = i;
			break;
		}
	lkpi_unlock(&wq->lock);
	if (slot < 0) {

		lkpi_bug(__FILE__, __LINE__, "a workqueue worker found no free slot");
	}

	while (__atomic_load_n(&wq->run, __ATOMIC_ACQUIRE)) {
		struct work_struct *w = NULL;
		u64 gen = lkpi_waitq_gen(&wq->wake);

		lkpi_lock(&wq->lock);
		if (!list_empty(&wq->items)) {
			w = list_first_entry(&wq->items, struct work_struct, entry);
			list_del_init(&w->entry);

			__atomic_fetch_and(&w->state, ~(1ul << WORK_PENDING_BIT), __ATOMIC_RELAXED);
			__atomic_fetch_or(&w->state, 1ul << WORK_RUNNING_BIT, __ATOMIC_RELEASE);
			wq->running[slot] = w;
			wq->busy++;
		}
		lkpi_unlock(&wq->lock);

		if (!w) {
			lkpi_waitq_wait(&wq->wake, gen, 50);
			continue;
		}
		if (w->func)
			w->func(w);
		lkpi_lock(&wq->lock);
		wq->running[slot] = NULL;
		wq->busy--;
		w->gen++;
		__atomic_fetch_and(&w->state, ~(1ul << WORK_RUNNING_BIT), __ATOMIC_RELEASE);
		lkpi_unlock(&wq->lock);
		__atomic_fetch_add(&wq_ran_count, 1, __ATOMIC_RELAXED);
		lkpi_waitq_wake(&wq->idle);
	}
	return NULL;
}

static struct workqueue_struct *sysq(const char *name, unsigned int flags)
{
	struct workqueue_struct *wq = lkpi_alloc_workqueue(name, flags, 0);

	if (!wq)
		lkpi_bug(__FILE__, __LINE__, "a system workqueue would not start");
	wq->is_system = 1;
	return wq;
}

void lkpi_wq_boot(void)
{
	if (system_wq)
		return;
	lkpi_lock_init(&timer_lock, "timers");
	lkpi_waitq_init(&timer_wake);
	lkpi_waitq_init(&timer_idle);
	__atomic_store_n(&timer_run, 1, __ATOMIC_RELEASE);
	if (lkpi_host_thread_start(timer_thread, NULL, "rtw89-timer", &timer_handle) != 0) {
		__atomic_store_n(&timer_run, 0, __ATOMIC_RELEASE);

		lkpi_bug(__FILE__, __LINE__, "the timer thread would not start");
	}

	lkpi_rcu_boot();

	system_wq = sysq("rtw89-sys", 0);
	system_highpri_wq = sysq("rtw89-hi", WQ_HIGHPRI);
	system_long_wq = sysq("rtw89-long", 0);
	system_unbound_wq = sysq("rtw89-unb", WQ_UNBOUND);
	system_freezable_wq = sysq("rtw89-frz", WQ_FREEZABLE);
	system_power_efficient_wq = sysq("rtw89-pwr", 0);

	system_bh_wq = system_wq;
	system_percpu_wq = system_wq;
	system_dfl_wq = system_wq;
}

void lkpi_wq_shutdown(void)
{
	struct workqueue_struct *q[6];
	unsigned n = 0;

	if (!system_wq)
		return;

	system_bh_wq = system_percpu_wq = system_dfl_wq = NULL;
	q[n++] = system_wq;
	q[n++] = system_highpri_wq;
	q[n++] = system_long_wq;
	q[n++] = system_unbound_wq;
	q[n++] = system_freezable_wq;
	q[n++] = system_power_efficient_wq;
	system_wq = system_highpri_wq = system_long_wq = NULL;
	system_unbound_wq = system_freezable_wq = system_power_efficient_wq = NULL;
	for (unsigned i = 0; i < n; i++)
		if (q[i]) {
			q[i]->is_system = 0;
			destroy_workqueue(q[i]);
		}
	lkpi_rcu_stop();
	__atomic_store_n(&timer_run, 0, __ATOMIC_RELEASE);
	lkpi_waitq_wake(&timer_wake);
	lkpi_host_thread_join(timer_handle);
	timer_handle = 0;
}
