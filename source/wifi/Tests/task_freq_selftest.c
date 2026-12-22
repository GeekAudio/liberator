/*
 * task_freq_selftest.c
 * RTW89 for macOS
 *
 * Gates for the kernel-thread compat (Daemon/rt/lkpi_task.c, on the real host threads in host_sync.c) and for the pure
 * frequency-to-channel rule (Daemon/rt/mac80211/lkpi_80211_rate.c). No system header here: see idr_tasklet_selftest.c.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include "../Daemon/rt/mac80211/lkpi_80211.h"

extern void *fake_calloc(unsigned long n);
extern void fake_free(void *p);
extern void say(const char *s);
extern void say_n(const char *s, int n, int f);
extern void nap_ms(int ms);
void *kzalloc(size_t n, gfp_t f) { (void)f; return fake_calloc(n); }
void kfree(const void *p) { fake_free((void *)p); }

struct lkpi80211_stats lkpi80211_stats;
int printk(const char *fmt, ...) { (void)fmt; return 0; }
int linuxkpi_debug_80211;
static int failures, checks;
#define CHECK(name, cond) do { checks++; if (!(cond)) { failures++; say("  FAIL: " name); } else say("  ok    " name); } while (0)

static struct task_struct *worker;
static int pending, ran, stop_seen;

/* the same loop mt76_worker uses: set the state, test the pending flag, sleep when there is none */
static int worker_fn(void *arg)
{
	(void)arg;
	for (;;) {
		set_current_state(TASK_INTERRUPTIBLE);
		if (kthread_should_park()) {
			kthread_parkme();
			continue;
		}
		if (kthread_should_stop()) {
			stop_seen = 1;
			break;
		}
		if (!__atomic_exchange_n(&pending, 0, __ATOMIC_SEQ_CST)) {
			schedule();
			continue;
		}
		set_current_state(TASK_RUNNING);
		__atomic_add_fetch(&ran, 1, __ATOMIC_SEQ_CST);
	}
	set_current_state(TASK_RUNNING);
	return 42;
}

static int quick_fn(void *arg) { (void)arg; return 7; }

static int wait_ran(int n)
{
	for (int i = 0; i < 200 && __atomic_load_n(&ran, __ATOMIC_SEQ_CST) < n; i++)
		nap_ms(10);
	return __atomic_load_n(&ran, __ATOMIC_SEQ_CST) >= n;
}

int main(void)
{
	int rc;

	say("== frequency to channel");
	CHECK("2412 is channel 1, 2472 is 13, 2484 is 14", linuxkpi_ieee80211_frequency_to_channel(2412, 0) == 1 &&
	    linuxkpi_ieee80211_frequency_to_channel(2472, 0) == 13 && linuxkpi_ieee80211_frequency_to_channel(2484, 0) == 14);
	CHECK("5180 is 36, 5825 is 165, 5005 is 1, 4915 is 183", linuxkpi_ieee80211_frequency_to_channel(5180, 0) == 36 &&
	    linuxkpi_ieee80211_frequency_to_channel(5825, 0) == 165 && linuxkpi_ieee80211_frequency_to_channel(5005, 0) == 1 &&
	    linuxkpi_ieee80211_frequency_to_channel(4915, 0) == 183);
	CHECK("6 GHz: 5935 is channel 2, 5955 is 1, 6115 is 33, 7115 is 233", linuxkpi_ieee80211_frequency_to_channel(5935, 0) == 2 &&
	    linuxkpi_ieee80211_frequency_to_channel(5955, 0) == 1 && linuxkpi_ieee80211_frequency_to_channel(6115, 0) == 33 &&
	    linuxkpi_ieee80211_frequency_to_channel(7115, 0) == 233);
	CHECK("not a channel: 0, 100, 2300, 4000, 5000 give 0", linuxkpi_ieee80211_frequency_to_channel(0, 0) == 0 &&
	    linuxkpi_ieee80211_frequency_to_channel(100, 0) == 0 && linuxkpi_ieee80211_frequency_to_channel(2300, 0) == 0 &&
	    linuxkpi_ieee80211_frequency_to_channel(4000, 0) == 0 && linuxkpi_ieee80211_frequency_to_channel(5000, 0) == 0);
	{
		int ok = 1;
		for (uint32_t ch = 1; ch <= 14; ch++)
			ok &= linuxkpi_ieee80211_frequency_to_channel(linuxkpi_ieee80211_channel_to_frequency(ch, NL80211_BAND_2GHZ), 0) == ch;
		for (uint32_t ch = 36; ch <= 177; ch += 4)
			ok &= linuxkpi_ieee80211_frequency_to_channel(linuxkpi_ieee80211_channel_to_frequency(ch, NL80211_BAND_5GHZ), 0) == ch;
		CHECK("round trip with channel_to_frequency on 2.4 and 5 GHz", ok);
	}

	say("== kernel thread");
	worker = kthread_run(worker_fn, NULL, "gate-worker");
	CHECK("kthread_run returns a task", !IS_ERR(worker) && worker != NULL);
	CHECK("a wakeup with work pending runs it", (__atomic_store_n(&pending, 1, __ATOMIC_SEQ_CST), wake_up_process(worker), wait_ran(1)));
	for (int i = 0; i < 20; i++) {
		__atomic_store_n(&pending, 1, __ATOMIC_SEQ_CST);
		wake_up_process(worker);
		nap_ms(2);
	}
	CHECK("twenty more wakeups all get served (none lost)", wait_ran(2) && __atomic_load_n(&pending, __ATOMIC_SEQ_CST) == 0);
	nap_ms(50);
	{ int before = __atomic_load_n(&ran, __ATOMIC_SEQ_CST); nap_ms(100);
	  CHECK("an idle worker sleeps: it does not spin", __atomic_load_n(&ran, __ATOMIC_SEQ_CST) == before); }
	say("== kernel thread: park and unpark (the mt76 worker stop/start pair)");
	{ int before;
	  CHECK("kthread_park returns 0 once the worker is parked", kthread_park(worker) == 0);
	  before = __atomic_load_n(&ran, __ATOMIC_SEQ_CST);
	  __atomic_store_n(&pending, 1, __ATOMIC_SEQ_CST);
	  wake_up_process(worker);
	  nap_ms(100);
	  CHECK("a parked worker does not run work, even when woken", __atomic_load_n(&ran, __ATOMIC_SEQ_CST) == before);
	  kthread_unpark(worker);
	  CHECK("unpark lets it run the work that arrived while parked", wait_ran(before + 1));
	  CHECK("park, unpark, park again works", kthread_park(worker) == 0 && (kthread_unpark(worker), 1)); }
	{ struct task_struct *w2 = kthread_run(worker_fn, NULL, "gate-worker2");
	  CHECK("a parked worker can still be stopped", kthread_park(w2) == 0 && kthread_stop(w2) == 42); }
	{ struct task_struct *q = kthread_run(quick_fn, NULL, "gate-quick");
	  nap_ms(100);
	  CHECK("park on a thread that already exited gives -ENOSYS, not a hang (negative control)", kthread_park(q) == -ENOSYS);
	  CHECK("... and kthread_stop still joins it with its result", kthread_stop(q) == 7); }
	rc = kthread_stop(worker);
	CHECK("kthread_stop wakes a sleeping worker, joins it and returns its result", rc == 42 && stop_seen == 1);
	CHECK("a thread the daemon started itself gets a current task", lkpi_current() != NULL && lkpi_current() == lkpi_current());
	say_n("checks and failures:", checks, failures);
	return failures ? 1 : 0;
}
