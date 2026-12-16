/*
 * idr_tasklet_selftest.c
 * RTW89 for macOS
 *
 * Gates for the IDR and tasklet compat (Daemon/rt/lkpi_idr.c, lkpi_tasklet.c). The work queue and the allocator are replaced by
 * small fakes so the contract of each is tested alone.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* The compat headers redefine libc names (memcpy and friends), so this file includes no system header: the allocator and the output
 * live in idr_tasklet_fakes.c, which includes only system headers. */
#include <lkpi/lkpi.h>

static int failures, checks;
#define CHECK(name, cond) do { checks++; if (!(cond)) { failures++; say("  FAIL: " name); } else say("  ok    " name); } while (0)

/* fakes: the allocator, and a work queue that queues until the test runs it */
extern void *fake_calloc(unsigned long n);
extern void *fake_realloc(void *p, unsigned long n);
extern void fake_free(void *p);
extern void say(const char *s);
extern void say_n(const char *s, int n, int f);
void *kzalloc(size_t n, gfp_t f) { (void)f; return fake_calloc(n); }
void *krealloc(const void *p, size_t n, gfp_t f) { (void)f; return fake_realloc((void *)p, n); }
void kfree(const void *p) { fake_free((void *)p); }
struct workqueue_struct *system_bh_wq = (struct workqueue_struct *)1;
static struct work_struct *queued[16];
static int nq;
void lkpi_init_work(struct work_struct *w, work_func_t fn) { memset(w, 0, sizeof(*w)); w->func = fn; }
bool queue_work(struct workqueue_struct *wq, struct work_struct *w)
{
	(void)wq;
	for (int i = 0; i < nq; i++)
		if (queued[i] == w)
			return false;
	queued[nq++] = w;
	return true;
}
bool flush_work(struct work_struct *w) { (void)w; return false; }
bool cancel_work_sync(struct work_struct *w)
{
	for (int i = 0; i < nq; i++)
		if (queued[i] == w) { queued[i] = queued[--nq]; return true; }
	return false;
}
static void run_queue(void)
{
	while (nq) {
		struct work_struct *w = queued[0];
		queued[0] = queued[--nq];
		w->func(w);
	}
}

static int ran;
static void tasklet_fn(unsigned long d) { ran += (int)d; }
static int ran_cb;
static void tasklet_cb(struct tasklet_struct *t) { (void)t; ran_cb++; }
static int each_sum;
static int each_fn(int id, void *p, void *data) { (void)p; (void)data; each_sum += id; return 0; }

int main(void)
{
	struct idr idr;
	int a, b, c, id;
	void *e;
	int one = 1, two = 2, three = 3;

	say("== idr");
	idr_init(&idr);
	CHECK("an empty idr is empty", idr_is_empty(&idr));
	a = idr_alloc(&idr, &one, 0, 0, GFP_KERNEL);
	b = idr_alloc(&idr, &two, 0, 0, GFP_KERNEL);
	CHECK("ids start at the lowest free one", a == 0 && b == 1);
	CHECK("find returns the pointer", idr_find(&idr, b) == &two && idr_find(&idr, 99) == NULL);
	CHECK("remove returns it and frees the id", idr_remove(&idr, a) == &one && idr_find(&idr, a) == NULL);
	c = idr_alloc(&idr, &three, 0, 0, GFP_KERNEL);
	CHECK("a freed id is the next one handed out", c == a);
	CHECK("start is honoured", idr_alloc(&idr, &one, 10, 0, GFP_KERNEL) == 10);
	CHECK("a range with nothing free fails with ENOSPC", idr_alloc(&idr, &one, 10, 11, GFP_KERNEL) == -ENOSPC);
	CHECK("a NULL pointer still takes its id", idr_alloc(&idr, NULL, 2, 3, GFP_KERNEL) == 2 && idr_alloc(&idr, &one, 2, 3, GFP_KERNEL) == -ENOSPC);
	CHECK("replace returns the old pointer", idr_replace(&idr, &two, c) == &three && idr_find(&idr, c) == &two);
	CHECK("replace of a free id is ENOENT", (long)idr_replace(&idr, &two, 50) == -ENOENT);
	CHECK("a huge end value is not a heap bomb", idr_alloc(&idr, &one, 1 << 28, 0, GFP_KERNEL) == -ENOSPC);
	each_sum = 0;
	idr_for_each(&idr, each_fn, NULL);
	CHECK("for_each visits every live id (0+1+2+10)", each_sum == 13);
	id = 0; each_sum = 0;
	idr_for_each_entry(&idr, e, id) each_sum++;
	CHECK("for_each_entry visits the non-NULL entries (0,1,10)", each_sum == 3);
	idr_remove(&idr, 0); idr_remove(&idr, 1); idr_remove(&idr, 2); idr_remove(&idr, 10);
	CHECK("emptied idr is empty again", idr_is_empty(&idr));
	{ struct idr cy; int x, y; idr_init(&cy);
	  x = idr_alloc_cyclic(&cy, &one, 1, 4, GFP_KERNEL); y = idr_alloc_cyclic(&cy, &one, 1, 4, GFP_KERNEL);
	  idr_remove(&cy, x);
	  CHECK("cyclic keeps going up before reusing", x == 1 && y == 2 && idr_alloc_cyclic(&cy, &one, 1, 4, GFP_KERNEL) == 3);
	  CHECK("cyclic wraps to the freed id at the end", idr_alloc_cyclic(&cy, &one, 1, 4, GFP_KERNEL) == 1);
	  idr_destroy(&cy); }
	idr_destroy(&idr);

	say("== tasklet");
	{
		struct tasklet_struct t, u;
		tasklet_init(&t, tasklet_fn, 5);
		tasklet_schedule(&t); tasklet_schedule(&t);
		run_queue();
		CHECK("two schedules before it runs run it once", ran == 5);
		tasklet_disable(&t);
		tasklet_schedule(&t); run_queue();
		CHECK("a disabled tasklet does not run", ran == 5);
		tasklet_enable(&t); run_queue();
		CHECK("enable runs the request kept while disabled", ran == 10);
		tasklet_disable(&t); tasklet_disable(&t); tasklet_schedule(&t); tasklet_enable(&t); run_queue();
		CHECK("a nested disable needs both enables", ran == 10);
		tasklet_enable(&t); run_queue();
		CHECK("the second enable runs it", ran == 15);
		tasklet_schedule(&t); tasklet_kill(&t); run_queue();
		CHECK("kill drops a pending run", ran == 15);
		tasklet_setup(&u, tasklet_cb);
		tasklet_schedule(&u); run_queue();
		CHECK("tasklet_setup passes the tasklet to the callback", ran_cb == 1);
		{ DECLARE_TASKLET(s, tasklet_fn, 1); tasklet_schedule(&s); run_queue();
		  CHECK("a statically declared tasklet runs", ran == 16); }
	}
	say_n("checks and failures:", checks, failures);
	return failures ? 1 : 0;
}
