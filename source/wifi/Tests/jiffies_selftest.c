/*
 * jiffies_selftest.c
 * RTW89 for macOS
 *
 * jiffies is a variable (lkpi/time.h) refreshed lazily by rt/host_time.c, with no clock thread. Gates: it is never stale at the
 * places Linux code can wait on it, a 100 ms+ timeout decided on the variable matches the old computed-on-read form, and the process
 * gained no thread. No lkpi header here: see idr_tasklet_selftest.c.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <mach/mach.h>

extern volatile unsigned long lkpi_jiffies;
extern uint64_t lkpi_host_mono_ns(void);
extern void lkpi_host_sleep_ns(uint64_t ns);
extern void lkpi_host_spin_ns(uint64_t ns);
extern void lkpi_jiffies_refresh(void);

static int failures, checks;
#define CHECK(name, cond) do { checks++; if (!(cond)) { failures++; printf("  FAIL: %s\n", name); } else printf("  ok    %s\n", name); } while (0)

static unsigned long old_form(void) { return (unsigned long)(lkpi_host_mono_ns() / 1000000ull); }
static long diff(unsigned long a, unsigned long b) { return (long)(a - b); }
static int nthreads(void)
{
	thread_act_array_t l; mach_msg_type_number_t n = 0;
	if (task_threads(mach_task_self(), &l, &n) != KERN_SUCCESS) return -1;
	return (int)n;
}

int main(void)
{
	int t0 = nthreads();
	unsigned long a, start;
	long d;

	/* a clock read refreshes it, and it equals the old computed-on-read value to within a tick */
	(void)lkpi_host_mono_ns();
	d = diff(lkpi_jiffies, old_form());
	CHECK("a clock read leaves jiffies within 1 tick of the old computed form", d >= -1 && d <= 1);

	/* a sleep returns with a fresh value: 120 ms must read as 120 ms or more, not as the stale value from before */
	a = lkpi_jiffies;
	lkpi_host_sleep_ns(120ull * 1000000ull);
	d = diff(lkpi_jiffies, a);
	CHECK("after a 120 ms sleep jiffies advanced by 120..130", d >= 120 && d <= 130);
	d = diff(lkpi_jiffies, old_form());
	CHECK("after the sleep jiffies equals the old form within 1 tick", d >= -1 && d <= 1);

	/* a spin-wait (udelay) returns fresh */
	a = lkpi_jiffies;
	lkpi_host_spin_ns(5ull * 1000000ull);
	d = diff(lkpi_jiffies, a);
	CHECK("after a 5 ms spin jiffies advanced by 5..8", d >= 5 && d <= 8);

	/* "while (time_before(jiffies, start + 100)) cpu_relax();" (cpu_relax refreshes) ends at 100..103 ms, like the old form */
	start = lkpi_jiffies;
	while (diff(lkpi_jiffies, start + 100) < 0)
		lkpi_jiffies_refresh();
	d = diff(lkpi_jiffies, start);
	CHECK("a 100 ms cpu_relax wait ends at 100..103 ms", d >= 100 && d <= 103);
	/* the same wait without the refresh never ends: this is what the lazy form rules out for code that does not call cpu_relax */
	start = lkpi_jiffies;
	{
		int spins = 0;
		while (diff(lkpi_jiffies, start + 100) < 0 && spins < 100000) spins++;
		CHECK("control: with no refresh the variable stands still (the wait would hang)", spins == 100000);
	}

	/* timeout decisions over 100..500 ms: variable vs old form, sampled after sleeps of each length */
	{
		unsigned ms[] = { 100, 150, 250, 500 };
		int ok = 1;
		for (unsigned i = 0; i < 4; i++) {
			unsigned long deadline_o = old_form() + ms[i], deadline_v = lkpi_jiffies + ms[i];
			lkpi_host_sleep_ns((uint64_t)(ms[i] - 40) * 1000000ull);
			int v_before = diff(deadline_v, lkpi_jiffies) > 0, o_before = diff(deadline_o, old_form()) > 0;
			lkpi_host_sleep_ns(80ull * 1000000ull);
			int v_after = diff(lkpi_jiffies, deadline_v) >= 0, o_after = diff(old_form(), deadline_o) >= 0;
			if (!(v_before && o_before && v_after && o_after)) { ok = 0; printf("    %u ms: v %d/%d old %d/%d\n", ms[i], v_before, v_after, o_before, o_after); }
		}
		CHECK("100/150/250/500 ms timeouts: not expired at -40 ms, expired at +40 ms, same as the old form", ok);
	}

	CHECK("no thread was added (a clock thread would be idle wakeups on every laptop)", nthreads() == t0);
	printf("checks and failures: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
