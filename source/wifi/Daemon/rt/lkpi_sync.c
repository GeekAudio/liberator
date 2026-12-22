/*
 * lkpi_sync.c
 * RTW89 for macOS
 *
 * Locks, lockdep, wait queues, completions and RCU.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

#define LOCK_MAGIC 0x6b636f6c69706b6cull

_Static_assert(sizeof(struct lkpi_lock) >= LKPI_HOST_MUTEX_WORDS * 8 + 8,
	       "struct lkpi_lock must hold a host mutex plus the init magic word");
_Static_assert(LKPI_HOST_MUTEX_WORDS == 8, "the magic word index below assumes 8 mutex words");
_Static_assert(sizeof(rwlock_t) >= LKPI_HOST_RWLOCK_WORDS * 8, "rwlock_t must hold a host rwlock");
_Static_assert(sizeof(struct lkpi_waitq) >= LKPI_HOST_MUTEX_WORDS * 8, "waitq mutex does not fit");
_Static_assert(sizeof(((struct lkpi_waitq *)0)->cond) >= LKPI_HOST_COND_WORDS * 8, "waitq cond does not fit");

#define MAGIC_WORD(l) ((l)->opaque[LKPI_HOST_MUTEX_WORDS])

static void lock_ensure(struct lkpi_lock *l)
{
	if (__atomic_load_n(&MAGIC_WORD(l), __ATOMIC_ACQUIRE) == LOCK_MAGIC)
		return;

	lkpi_host_global_lock();
	if (__atomic_load_n(&MAGIC_WORD(l), __ATOMIC_RELAXED) != LOCK_MAGIC) {
		lkpi_host_mutex_init(l->opaque);
		__atomic_store_n(&MAGIC_WORD(l), LOCK_MAGIC, __ATOMIC_RELEASE);
	}
	lkpi_host_global_unlock();
}

void lkpi_lock_init(struct lkpi_lock *l, const char *name)
{

	lock_ensure(l);
	l->name = name;
	l->owner = NULL;
}

void lkpi_lock_destroy(struct lkpi_lock *l)
{
	if (__atomic_load_n(&MAGIC_WORD(l), __ATOMIC_ACQUIRE) != LOCK_MAGIC)
		return;
	if (l->owner)
		lkpi_warn(__FILE__, __LINE__, "destroying a held lock", "lock %s still held by %llu",
			  l->name ? l->name : "(anon)", (unsigned long long)(uintptr_t)l->owner);
	__atomic_store_n(&MAGIC_WORD(l), 0, __ATOMIC_RELAXED);
	lkpi_host_mutex_destroy(l->opaque);
}

void lkpi_lock(struct lkpi_lock *l)
{
	void *self = (void *)(uintptr_t)lkpi_host_self();

	lock_ensure(l);

	if (l->owner == self)
		lkpi_warn(__FILE__, __LINE__, "recursive acquisition",
			  "lock %s already held by this thread — this will deadlock", l->name ? l->name : "(anon)");
	lkpi_host_mutex_lock(l->opaque);
	l->owner = self;
}

void lkpi_unlock(struct lkpi_lock *l)
{
	void *self = (void *)(uintptr_t)lkpi_host_self();

	if (__atomic_load_n(&MAGIC_WORD(l), __ATOMIC_ACQUIRE) != LOCK_MAGIC) {
		lkpi_warn(__FILE__, __LINE__, "unlock of an uninitialised lock", "lock at %p", (void *)l);
		return;
	}
	if (l->owner != self)
		lkpi_warn(__FILE__, __LINE__, "unlock by a thread that does not hold it",
			  "lock %s owner=%llu self=%llu", l->name ? l->name : "(anon)",
			  (unsigned long long)(uintptr_t)l->owner, (unsigned long long)(uintptr_t)self);
	l->owner = NULL;
	lkpi_host_mutex_unlock(l->opaque);
}

int lkpi_trylock(struct lkpi_lock *l)
{
	lock_ensure(l);

	if (!lkpi_host_mutex_trylock(l->opaque))
		return 0;
	l->owner = (void *)(uintptr_t)lkpi_host_self();
	return 1;
}

bool lkpi_lock_held(const struct lkpi_lock *l)
{

	return l->owner == (void *)(uintptr_t)lkpi_host_self();
}

void lkpi_lockdep_fail(const char *what, const char *file, int line)
{
	static int fatal = -1;

	lkpi_warn(file, line, what, "lockdep: %s", what ? what : "assertion failed");
	if (fatal < 0) {
		const char *e = lkpi_host_getenv("LKPI_LOCKDEP_FATAL");

		fatal = e && *e && *e != '0';
	}

	if (fatal)
		lkpi_bug(file, line, "LKPI_LOCKDEP_FATAL=1");
}

void lkpi_rwlock_init(rwlock_t *l, const char *name)
{
	lkpi_host_rwlock_init(l->opaque);
	l->name = name;
}

void lkpi_read_lock(rwlock_t *l) { lkpi_host_rwlock_rdlock(l->opaque); }
void lkpi_read_unlock(rwlock_t *l) { lkpi_host_rwlock_rdunlock(l->opaque); }
void lkpi_write_lock(rwlock_t *l) { lkpi_host_rwlock_wrlock(l->opaque); }
void lkpi_write_unlock(rwlock_t *l) { lkpi_host_rwlock_wrunlock(l->opaque); }

#define WAITQ_MAGIC 0x57414954514d4147ull

static void wq_make(struct lkpi_waitq *q)
{
	lkpi_host_mutex_init(q->opaque);
	lkpi_host_cond_init(q->cond);
	q->gen = 0;
	__atomic_store_n(&q->magic, WAITQ_MAGIC, __ATOMIC_RELEASE);
}

static void wq_ensure(struct lkpi_waitq *q)
{
	if (__atomic_load_n(&q->magic, __ATOMIC_ACQUIRE) == WAITQ_MAGIC)
		return;
	lkpi_host_global_lock();
	if (__atomic_load_n(&q->magic, __ATOMIC_RELAXED) != WAITQ_MAGIC)
		wq_make(q);
	lkpi_host_global_unlock();
}

void lkpi_waitq_init(struct lkpi_waitq *q)
{

	wq_make(q);
}

void lkpi_waitq_wake(struct lkpi_waitq *q)
{
	wq_ensure(q);
	lkpi_host_mutex_lock(q->opaque);
	q->gen++;
	lkpi_host_cond_broadcast(q->cond);
	lkpi_host_mutex_unlock(q->opaque);
}

u64 lkpi_waitq_gen(struct lkpi_waitq *q)
{
	u64 g;

	wq_ensure(q);
	lkpi_host_mutex_lock(q->opaque);
	g = q->gen;
	lkpi_host_mutex_unlock(q->opaque);
	return g;
}

#define FOREVER_CHUNK_NS (100ull * NSEC_PER_MSEC)

long lkpi_waitq_wait(struct lkpi_waitq *q, u64 gen, long timeout_jiffies)
{
	u64 deadline;
	long left;

	wq_ensure(q);
	if (timeout_jiffies < 0)
		timeout_jiffies = 0;
	lkpi_host_mutex_lock(q->opaque);
	if (q->gen != gen) {

		lkpi_host_mutex_unlock(q->opaque);
		return timeout_jiffies > 0 ? timeout_jiffies : 1;
	}
	if (timeout_jiffies == MAX_SCHEDULE_TIMEOUT) {
		while (q->gen == gen)
			lkpi_host_cond_wait(q->cond, q->opaque, FOREVER_CHUNK_NS);
		lkpi_host_mutex_unlock(q->opaque);
		return MAX_SCHEDULE_TIMEOUT;
	}
	deadline = lkpi_host_mono_ns() + (u64)timeout_jiffies * NSEC_PER_MSEC;
	for (;;) {
		u64 now = lkpi_host_mono_ns();

		if (q->gen != gen)
			break;
		if (now >= deadline)
			break;
		lkpi_host_cond_wait(q->cond, q->opaque, deadline - now);
	}
	{
		u64 now = lkpi_host_mono_ns();

		left = now >= deadline ? 0 : (long)((deadline - now) / NSEC_PER_MSEC);

		if (q->gen != gen && left == 0)
			left = 1;
		if (q->gen == gen)
			left = 0;
	}
	lkpi_host_mutex_unlock(q->opaque);
	return left;
}

void init_completion(struct completion *c)
{

	c->done = 0;
	wq_make(&c->q);
}

void reinit_completion(struct completion *c)
{
	wq_ensure(&c->q);
	lkpi_host_mutex_lock(c->q.opaque);

	c->done = 0;
	lkpi_host_mutex_unlock(c->q.opaque);
}

void complete(struct completion *c)
{
	wq_ensure(&c->q);
	lkpi_host_mutex_lock(c->q.opaque);
	if (c->done != UINT_MAX)
		c->done++;
	c->q.gen++;
	lkpi_host_cond_broadcast(c->q.cond);
	lkpi_host_mutex_unlock(c->q.opaque);
}

void complete_all(struct completion *c)
{
	wq_ensure(&c->q);
	lkpi_host_mutex_lock(c->q.opaque);
	c->done = UINT_MAX;
	c->q.gen++;
	lkpi_host_cond_broadcast(c->q.cond);
	lkpi_host_mutex_unlock(c->q.opaque);
}

bool completion_done(struct completion *c)
{
	bool r;

	wq_ensure(&c->q);
	lkpi_host_mutex_lock(c->q.opaque);
	r = c->done != 0;
	lkpi_host_mutex_unlock(c->q.opaque);
	return r;
}

bool try_wait_for_completion(struct completion *c)
{
	bool r;

	wq_ensure(&c->q);
	lkpi_host_mutex_lock(c->q.opaque);
	r = c->done != 0;
	if (r && c->done != UINT_MAX)
		c->done--;
	lkpi_host_mutex_unlock(c->q.opaque);
	return r;
}

unsigned long wait_for_completion_timeout(struct completion *c, unsigned long timeout)
{
	u64 deadline;
	unsigned long left;

	wq_ensure(&c->q);
	lkpi_host_mutex_lock(c->q.opaque);
	deadline = lkpi_host_mono_ns() + (u64)timeout * NSEC_PER_MSEC;
	for (;;) {
		u64 now;

		if (c->done)
			break;
		now = lkpi_host_mono_ns();
		if (now >= deadline)
			break;
		lkpi_host_cond_wait(c->q.cond, c->q.opaque, deadline - now);
	}
	if (c->done) {
		u64 now = lkpi_host_mono_ns();

		if (c->done != UINT_MAX)
			c->done--;
		left = now >= deadline ? 1 : (unsigned long)((deadline - now) / NSEC_PER_MSEC);
		if (left == 0)
			left = 1;
	} else {
		left = 0;
	}
	lkpi_host_mutex_unlock(c->q.opaque);
	return left;
}

void wait_for_completion(struct completion *c)
{
	wq_ensure(&c->q);
	lkpi_host_mutex_lock(c->q.opaque);
	while (!c->done)
		lkpi_host_cond_wait(c->q.cond, c->q.opaque, FOREVER_CHUNK_NS);
	if (c->done != UINT_MAX)
		c->done--;
	lkpi_host_mutex_unlock(c->q.opaque);
}

static uint64_t rcu_gp[LKPI_HOST_RWLOCK_WORDS];
static int rcu_gp_ready;
static __thread unsigned rcu_nest;

#define RCU_PENDING_SLOTS 256

struct rcu_pending {
	void *obj;
	struct rcu_head *h;
};

static struct rcu_pending rcu_slots[RCU_PENDING_SLOTS];
static unsigned rcu_slot_count;
static struct lkpi_lock rcu_lock;
static u64 rcu_leaked_bytes;
static unsigned rcu_leaked_count;
static unsigned rcu_sync_in_read;
static int rcu_thread_run;
static uint64_t rcu_thread_handle;

static void rcu_gp_ensure(void)
{
	if (__atomic_load_n(&rcu_gp_ready, __ATOMIC_ACQUIRE))
		return;
	lkpi_host_global_lock();
	if (!__atomic_load_n(&rcu_gp_ready, __ATOMIC_RELAXED)) {
		lkpi_host_rwlock_init(rcu_gp);
		__atomic_store_n(&rcu_gp_ready, 1, __ATOMIC_RELEASE);
	}
	lkpi_host_global_unlock();
}

void rcu_read_lock(void)
{
	rcu_gp_ensure();

	if (rcu_nest++ == 0)
		lkpi_host_rwlock_rdlock(rcu_gp);
}

void rcu_read_unlock(void)
{
	if (rcu_nest == 0) {
		lkpi_warn(__FILE__, __LINE__, "rcu_read_unlock with no read section", "%s", "unbalanced");
		return;
	}
	if (--rcu_nest == 0)
		lkpi_host_rwlock_rdunlock(rcu_gp);
}

bool rcu_read_lock_held(void)
{
	return rcu_nest != 0;
}

void synchronize_rcu(void)
{
	rcu_gp_ensure();
	if (rcu_nest != 0) {

		__atomic_fetch_add(&rcu_sync_in_read, 1, __ATOMIC_RELAXED);
		lkpi_warn(__FILE__, __LINE__, "synchronize_rcu inside an RCU read section",
			  "nesting=%u — NOT waiting for a grace period", rcu_nest);
		return;
	}
	lkpi_host_rwlock_wrlock(rcu_gp);
	lkpi_host_rwlock_wrunlock(rcu_gp);
}

static void rcu_drain(void)
{
	struct rcu_pending batch[RCU_PENDING_SLOTS];
	unsigned n;

	lkpi_lock(&rcu_lock);
	n = rcu_slot_count;
	for (unsigned i = 0; i < n; i++)
		batch[i] = rcu_slots[i];
	rcu_slot_count = 0;
	lkpi_unlock(&rcu_lock);
	if (n == 0)
		return;
	synchronize_rcu();
	for (unsigned i = 0; i < n; i++) {
		if (batch[i].obj)
			kfree(batch[i].obj);
		else if (batch[i].h && batch[i].h->func)
			batch[i].h->func(batch[i].h);
	}
}

static void queue_pending(void *obj, struct rcu_head *h)
{
	lkpi_lock(&rcu_lock);
	if (rcu_slot_count < RCU_PENDING_SLOTS) {
		rcu_slots[rcu_slot_count].obj = obj;
		rcu_slots[rcu_slot_count].h = h;
		rcu_slot_count++;
		lkpi_unlock(&rcu_lock);
		return;
	}
	rcu_leaked_count++;
	if (obj)
		rcu_leaked_bytes += lkpi_host_usable_size(obj);
	lkpi_unlock(&rcu_lock);

	lkpi_warn(__FILE__, __LINE__, "RCU pending list full",
		  "LEAKING an object (%u leaked, %llu bytes) — the grace-period thread is not draining",
		  rcu_leaked_count, (unsigned long long)rcu_leaked_bytes);
}

void call_rcu(struct rcu_head *h, rcu_callback_t fn)
{
	if (!h || !fn)
		return;
	h->func = fn;
	h->next = NULL;
	if (rcu_nest == 0) {

		synchronize_rcu();
		fn(h);
		return;
	}
	queue_pending(NULL, h);
}

void lkpi_kfree_rcu(void *obj, struct rcu_head *h)
{
	if (!obj)
		return;
	if (rcu_nest == 0) {
		synchronize_rcu();
		kfree(obj);
		return;
	}

	queue_pending(obj, h);
}

void rcu_barrier(void)
{

	rcu_drain();
	rcu_drain();
}

unsigned lkpi_rcu_pending(void)
{
	unsigned n;

	lkpi_lock(&rcu_lock);
	n = rcu_slot_count;
	lkpi_unlock(&rcu_lock);
	return n;
}

unsigned lkpi_rcu_sync_in_read(void)
{
	return __atomic_load_n(&rcu_sync_in_read, __ATOMIC_RELAXED);
}

unsigned lkpi_rcu_leaked(void)
{
	return rcu_leaked_count;
}

static void *rcu_thread(void *arg)
{
	(void)arg;
	while (__atomic_load_n(&rcu_thread_run, __ATOMIC_ACQUIRE)) {
		if (lkpi_rcu_pending())
			rcu_drain();
		lkpi_host_sleep_ns(10ull * NSEC_PER_MSEC);
	}
	rcu_drain();
	return NULL;
}

void lkpi_rcu_boot(void)
{
	if (rcu_thread_run)
		return;
	lkpi_lock_init(&rcu_lock, "rcu_pending");
	rcu_gp_ensure();
	__atomic_store_n(&rcu_thread_run, 1, __ATOMIC_RELEASE);
	if (lkpi_host_thread_start(rcu_thread, NULL, "rtw89-rcu", &rcu_thread_handle) != 0) {

		__atomic_store_n(&rcu_thread_run, 0, __ATOMIC_RELEASE);
		lkpi_bug(__FILE__, __LINE__, "the RCU grace-period thread would not start");
	}
}

void lkpi_rcu_stop(void)
{
	if (!rcu_thread_run)
		return;
	__atomic_store_n(&rcu_thread_run, 0, __ATOMIC_RELEASE);
	lkpi_host_thread_join(rcu_thread_handle);
	rcu_thread_handle = 0;
	if (rcu_leaked_count)
		printk(KERN_ERR "rcu: %u objects (%llu bytes) were LEAKED because the pending list overflowed\n",
		       rcu_leaked_count, (unsigned long long)rcu_leaked_bytes);
}
