/*
 * host_sync.c
 * RTW89 for macOS
 *
 * The macOS half of the seam: pthread mutexes, rwlocks, condition variables, threads.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <pthread.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <lkpi/host.h>

_Static_assert(sizeof(pthread_mutex_t) <= LKPI_HOST_MUTEX_WORDS * 8,
               "pthread_mutex_t does not fit LKPI_HOST_MUTEX_WORDS u64s — raise the macro AND lkpi/sync.h's opaque[]");
_Static_assert(sizeof(pthread_cond_t) <= LKPI_HOST_COND_WORDS * 8,
               "pthread_cond_t does not fit LKPI_HOST_COND_WORDS u64s");
_Static_assert(sizeof(pthread_rwlock_t) <= LKPI_HOST_RWLOCK_WORDS * 8,
               "pthread_rwlock_t does not fit LKPI_HOST_RWLOCK_WORDS u64s");
_Static_assert(_Alignof(pthread_mutex_t) <= 8 && _Alignof(pthread_cond_t) <= 8 && _Alignof(pthread_rwlock_t) <= 8,
               "a u64 array is only 8-byte aligned; a pthread type needing more cannot live in one");

static void must(int rc, const char *what)
{
	if (rc == 0)
		return;

	{
		char b[160];
		int n = snprintf(b, sizeof(b), "lkpi_host_sync: %s failed, errno %d (%s) — aborting\n", what, rc,
		                 strerror(rc));

		if (n > 0)
			(void)write(2, b, (size_t)n);
	}
	abort();
}

void lkpi_host_mutex_init(void *storage)
{
	must(pthread_mutex_init((pthread_mutex_t *)storage, NULL), "pthread_mutex_init");
}

void lkpi_host_mutex_destroy(void *storage)
{

	must(pthread_mutex_destroy((pthread_mutex_t *)storage), "pthread_mutex_destroy");
}

void lkpi_host_mutex_lock(void *storage)
{
	must(pthread_mutex_lock((pthread_mutex_t *)storage), "pthread_mutex_lock");
}

void lkpi_host_mutex_unlock(void *storage)
{
	must(pthread_mutex_unlock((pthread_mutex_t *)storage), "pthread_mutex_unlock");
}

int lkpi_host_mutex_trylock(void *storage)
{
	int rc = pthread_mutex_trylock((pthread_mutex_t *)storage);

	if (rc == EBUSY)
		return 0;
	must(rc, "pthread_mutex_trylock");
	return 1;
}

void lkpi_host_rwlock_init(void *storage)
{
	must(pthread_rwlock_init((pthread_rwlock_t *)storage, NULL), "pthread_rwlock_init");
}

void lkpi_host_rwlock_destroy(void *storage)
{
	must(pthread_rwlock_destroy((pthread_rwlock_t *)storage), "pthread_rwlock_destroy");
}

void lkpi_host_rwlock_rdlock(void *storage)
{
	must(pthread_rwlock_rdlock((pthread_rwlock_t *)storage), "pthread_rwlock_rdlock");
}

void lkpi_host_rwlock_rdunlock(void *storage)
{
	must(pthread_rwlock_unlock((pthread_rwlock_t *)storage), "pthread_rwlock_unlock(rd)");
}

void lkpi_host_rwlock_wrlock(void *storage)
{
	must(pthread_rwlock_wrlock((pthread_rwlock_t *)storage), "pthread_rwlock_wrlock");
}

void lkpi_host_rwlock_wrunlock(void *storage)
{
	must(pthread_rwlock_unlock((pthread_rwlock_t *)storage), "pthread_rwlock_unlock(wr)");
}

void lkpi_host_cond_init(void *storage)
{
	must(pthread_cond_init((pthread_cond_t *)storage, NULL), "pthread_cond_init");
}

void lkpi_host_cond_destroy(void *storage)
{
	must(pthread_cond_destroy((pthread_cond_t *)storage), "pthread_cond_destroy");
}

void lkpi_host_cond_broadcast(void *storage)
{
	must(pthread_cond_broadcast((pthread_cond_t *)storage), "pthread_cond_broadcast");
}

int lkpi_host_cond_wait(void *cond, void *mutex, uint64_t ns)
{
	int rc;

	if (ns == 0) {
		must(pthread_cond_wait((pthread_cond_t *)cond, (pthread_mutex_t *)mutex), "pthread_cond_wait");
		return 0;
	}

	{
		struct timespec rel;

		rel.tv_sec = (time_t)(ns / 1000000000ull);
		rel.tv_nsec = (long)(ns % 1000000000ull);
		rc = pthread_cond_timedwait_relative_np((pthread_cond_t *)cond, (pthread_mutex_t *)mutex, &rel);
	}
	if (rc == ETIMEDOUT)
		return 110;
	must(rc, "pthread_cond_timedwait_relative_np");
	return 0;
}

static pthread_mutex_t g_global = PTHREAD_MUTEX_INITIALIZER;

static __thread int g_global_depth;

void lkpi_host_global_lock(void)
{

	if (g_global_depth) {
		char b[224];
		int n = snprintf(b, sizeof(b),
		                 "lkpi_host_sync: RE-ENTRANT lkpi_host_global_lock() on thread %llu — a lazy-init path "
		                 "called another lazy-init path. This is the deadlock, reported instead of taken.\n",
		                 (unsigned long long)lkpi_host_self());

		if (n > 0)
			(void)write(2, b, (size_t)n);
		abort();
	}
	must(pthread_mutex_lock(&g_global), "global pthread_mutex_lock");
	g_global_depth = 1;
}

void lkpi_host_global_unlock(void)
{
	g_global_depth = 0;
	must(pthread_mutex_unlock(&g_global), "global pthread_mutex_unlock");
}

uint64_t lkpi_host_self(void)
{
	static __thread uint64_t cached;

	if (cached == 0) {
		uint64_t tid = 0;

		(void)pthread_threadid_np(NULL, &tid);

		cached = tid ? tid : (uint64_t)(uintptr_t)pthread_self();
		if (cached == 0)
			cached = 1;
	}
	return cached;
}

struct start_arg {
	void *(*fn)(void *);
	void *arg;
	char name[48];
};

static void *trampoline(void *raw)
{
	struct start_arg a = *(struct start_arg *)raw;

	free(raw);

	pthread_setname_np(a.name);
	return a.fn(a.arg);
}

int lkpi_host_thread_start(void *(*fn)(void *), void *arg, const char *name, uint64_t *out_handle)
{
	struct start_arg *a;
	pthread_t t;
	int rc;

	if (out_handle)
		*out_handle = 0;
	a = (struct start_arg *)calloc(1, sizeof(*a));
	if (!a)
		return 12;
	a->fn = fn;
	a->arg = arg;
	if (name) {
		size_t i;

		for (i = 0; i + 1 < sizeof(a->name) && name[i]; i++)
			a->name[i] = name[i];
		a->name[i] = '\0';
	}
	rc = pthread_create(&t, NULL, trampoline, a);
	if (rc != 0) {
		free(a);

		return rc == EAGAIN ? 11 : (rc == ENOMEM ? 12 : 22);
	}
	if (out_handle)
		*out_handle = (uint64_t)(uintptr_t)t;
	return 0;
}

void lkpi_host_thread_join(uint64_t handle)
{
	if (!handle)
		return;

	{
		int rc = pthread_join((pthread_t)(uintptr_t)handle, NULL);

		if (rc != 0 && rc != ESRCH && rc != EINVAL)
			must(rc, "pthread_join");
	}
}
