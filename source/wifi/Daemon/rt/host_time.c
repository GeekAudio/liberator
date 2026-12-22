/*
 * host_time.c
 * RTW89 for macOS
 *
 * The macOS half of the clocks.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <mach/mach_time.h>
#include <time.h>
#include <errno.h>

#include <lkpi/host.h>

static mach_timebase_info_data_t tb;

/* The variable behind the "jiffies" macro (lkpi/time.h). There is no clock thread: nothing wakes the daemon to tick it. It is refreshed
 * lazily, on every clock read and when a sleep, a spin-wait or a cpu_relax() returns, which are the only places Linux code can be waiting
 * for jiffies to move. Between those points nothing runs that could observe it stale. */
volatile unsigned long lkpi_jiffies;

static inline uint64_t ticks_to_ns(uint64_t t)
{
	if (tb.denom == 0)
		mach_timebase_info(&tb);
	if (tb.numer == tb.denom)
		return t;

	return (uint64_t)(((__uint128_t)t * tb.numer) / tb.denom);
}

uint64_t lkpi_host_mono_ns(void)
{
	uint64_t ns = ticks_to_ns(mach_absolute_time());

	lkpi_jiffies = (unsigned long)(ns / 1000000ull);
	return ns;
}

void lkpi_jiffies_refresh(void)
{
	(void)lkpi_host_mono_ns();
}

uint64_t lkpi_host_boot_ns(void)
{
	return ticks_to_ns(mach_continuous_time());
}

uint64_t lkpi_host_real_ns(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
		return 0;
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void lkpi_host_sleep_ns(uint64_t ns)
{
	struct timespec req, rem;

	if (ns == 0)
		return;
	req.tv_sec = (time_t)(ns / 1000000000ull);
	req.tv_nsec = (long)(ns % 1000000000ull);

	while (nanosleep(&req, &rem) != 0 && errno == EINTR)
		req = rem;
	lkpi_jiffies_refresh();
}

void lkpi_host_spin_ns(uint64_t ns)
{
	uint64_t deadline;

	if (ns == 0)
		return;
	if (tb.denom == 0)
		mach_timebase_info(&tb);

	deadline = mach_absolute_time() +
		   (tb.numer == tb.denom ? ns : (uint64_t)(((__uint128_t)ns * tb.denom) / tb.numer));
	while (mach_absolute_time() < deadline)
		__asm__ __volatile__("pause" ::: "memory");
	lkpi_jiffies_refresh();
}
