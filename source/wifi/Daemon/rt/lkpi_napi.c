/*
 * lkpi_napi.c
 * RTW89 for macOS
 *
 * NAPI as one poll thread per napi_struct, and the dummy netdev that owns it.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

struct napi_rt {
	uint64_t handle;
	uint64_t tid;
	struct lkpi_waitq wake;
	int run;
	int started;
};

static unsigned napi_poll_count;
static unsigned napi_missed_count;

unsigned lkpi_napi_polls(void) { return __atomic_load_n(&napi_poll_count, __ATOMIC_RELAXED); }
static unsigned napi_gro_drops;
unsigned lkpi_napi_gro_dropped(void) { return __atomic_load_n(&napi_gro_drops, __ATOMIC_RELAXED); }

int napi_gro_receive(struct napi_struct *napi, struct sk_buff *skb)
{
	(void)napi;
	if (__atomic_fetch_add(&napi_gro_drops, 1, __ATOMIC_RELAXED) == 0)
		printk(KERN_WARNING "RX DROP STUB: no host network stack is bound, every frame handed to napi_gro_receive/netif_receive_skb(_list) is dropped; a driver using them reads as no RX\n");
	kfree_skb(skb);
	return 0;
}

/* RX DROP STUB. netif_receive_skb(), netif_receive_skb_list() and napi_gro_receive() hand a frame to the host network stack, and the daemon
 * has none bound: EVERY frame that reaches them is freed. A driver that delivers received data this way shows "no RX" with a healthy
 * radio. rtw89 never calls them (grep of Linux/rtw89 finds no use; it delivers through ieee80211_rx), so this costs it nothing, but mt76
 * (mt7925, via napi_gro_receive/netif_receive_skb_list on its data path) is blind until a delivery path is wired. The first drop logs
 * a warning, and lkpi_napi_gro_dropped() returns the running count so a bring-up check can read it. */
int netif_receive_skb(struct sk_buff *skb)
{
	return napi_gro_receive(NULL, skb);
}

void netif_receive_skb_list(struct list_head *head)
{
	struct sk_buff *skb, *next;

	list_for_each_entry_safe(skb, next, head, list) {
		list_del_init(&skb->list);
		(void)napi_gro_receive(NULL, skb);
	}
}

unsigned lkpi_napi_missed(void) { return __atomic_load_n(&napi_missed_count, __ATOMIC_RELAXED); }

static void *napi_thread(void *arg)
{
	struct napi_struct *n = (struct napi_struct *)arg;
	struct napi_rt *rt = (struct napi_rt *)n->thread;

	rt->tid = lkpi_host_self();
	while (__atomic_load_n(&rt->run, __ATOMIC_ACQUIRE)) {
		u64 gen = lkpi_waitq_gen(&rt->wake);
		unsigned long st = __atomic_load_n(&n->state, __ATOMIC_ACQUIRE);

		if (st & BIT(LKPI_NAPI_DISABLE)) {
			lkpi_waitq_wait(&rt->wake, gen, 50);
			continue;
		}
		if (!(st & BIT(LKPI_NAPI_SCHED))) {

			lkpi_waitq_wait(&rt->wake, gen, 50);
			continue;
		}
		set_bit(LKPI_NAPI_POLLING, &n->state);
		if (n->poll)
			(void)n->poll(n, n->weight);
		clear_bit(LKPI_NAPI_POLLING, &n->state);
		__atomic_fetch_add(&napi_poll_count, 1, __ATOMIC_RELAXED);
		lkpi_waitq_wake(&n->idle.q);

	}
	return NULL;
}

void netif_napi_add_weight(struct net_device *dev, struct napi_struct *napi, int (*poll)(struct napi_struct *, int),
			   int weight)
{
	struct napi_rt *rt;

	napi->state = 0;
	napi->weight = weight > 0 ? weight : NAPI_POLL_WEIGHT;
	napi->poll = poll;
	napi->dev = dev;
	lkpi_waitq_init(&napi->idle.q);
	rt = (struct napi_rt *)kzalloc(sizeof(*rt), GFP_KERNEL);
	if (!rt) {

		lkpi_bug(__FILE__, __LINE__, "netif_napi_add_weight could not allocate runtime state");
	}
	lkpi_waitq_init(&rt->wake);
	napi->thread = rt;

	set_bit(LKPI_NAPI_DISABLE, &napi->state);
}

void netif_napi_del(struct napi_struct *napi)
{
	struct napi_rt *rt = (struct napi_rt *)napi->thread;

	if (!rt)
		return;
	napi_disable(napi);
	__atomic_store_n(&rt->run, 0, __ATOMIC_RELEASE);
	lkpi_waitq_wake(&rt->wake);
	if (rt->started)
		lkpi_host_thread_join(rt->handle);
	napi->thread = NULL;
	kfree(rt);
}

void napi_enable(struct napi_struct *napi)
{
	struct napi_rt *rt = (struct napi_rt *)napi->thread;

	if (!rt) {
		lkpi_warn(__FILE__, __LINE__, "napi_enable before netif_napi_add", "napi at %p", (void *)napi);
		return;
	}
	clear_bit(LKPI_NAPI_SCHED, &napi->state);
	clear_bit(LKPI_NAPI_MISSED, &napi->state);
	clear_bit(LKPI_NAPI_DISABLE, &napi->state);
	if (!rt->started) {
		__atomic_store_n(&rt->run, 1, __ATOMIC_RELEASE);
		if (lkpi_host_thread_start(napi_thread, napi, "rtw89-napi", &rt->handle) != 0) {
			__atomic_store_n(&rt->run, 0, __ATOMIC_RELEASE);
			lkpi_bug(__FILE__, __LINE__, "the NAPI poll thread would not start");
		}
		rt->started = 1;
	}
	lkpi_waitq_wake(&rt->wake);
}

void napi_disable(struct napi_struct *napi)
{
	struct napi_rt *rt = (struct napi_rt *)napi->thread;

	set_bit(LKPI_NAPI_DISABLE, &napi->state);
	if (rt)
		lkpi_waitq_wake(&rt->wake);

	napi_synchronize(napi);
	clear_bit(LKPI_NAPI_SCHED, &napi->state);
	clear_bit(LKPI_NAPI_MISSED, &napi->state);
}

void napi_synchronize(const struct napi_struct *napi)
{
	struct napi_struct *n = (struct napi_struct *)napi;
	struct napi_rt *rt = (struct napi_rt *)n->thread;
	u64 self = lkpi_host_self();

	for (;;) {
		u64 gen = lkpi_waitq_gen(&n->idle.q);

		if (!(__atomic_load_n(&n->state, __ATOMIC_ACQUIRE) & BIT(LKPI_NAPI_POLLING)))
			return;
		if (rt && rt->tid == self) {

			lkpi_warn(__FILE__, __LINE__, "napi_synchronize from inside poll()", "%s", "not waiting");
			return;
		}
		lkpi_waitq_wait(&n->idle.q, gen, 100);
	}
}

bool napi_schedule_prep(struct napi_struct *napi)
{
	unsigned long old, want;

	for (;;) {
		old = __atomic_load_n(&napi->state, __ATOMIC_ACQUIRE);
		if (old & BIT(LKPI_NAPI_DISABLE))
			return false;
		if (old & BIT(LKPI_NAPI_SCHED)) {

			want = old | BIT(LKPI_NAPI_MISSED);
			if (want == old)
				return false;
			if (__atomic_compare_exchange_n(&napi->state, &old, want, false, __ATOMIC_ACQ_REL,
							__ATOMIC_ACQUIRE)) {
				__atomic_fetch_add(&napi_missed_count, 1, __ATOMIC_RELAXED);
				return false;
			}
			continue;
		}
		want = old | BIT(LKPI_NAPI_SCHED);
		if (__atomic_compare_exchange_n(&napi->state, &old, want, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
			return true;
	}
}

void __napi_schedule(struct napi_struct *napi)
{
	struct napi_rt *rt = (struct napi_rt *)napi->thread;

	if (!rt) {
		lkpi_warn(__FILE__, __LINE__, "__napi_schedule with no poll thread", "napi at %p", (void *)napi);
		return;
	}
	lkpi_waitq_wake(&rt->wake);
}

bool napi_complete_done(struct napi_struct *napi, int work_done)
{
	struct napi_rt *rt = (struct napi_rt *)napi->thread;
	unsigned long old, want;

	if (work_done >= napi->weight)
		return false;
	for (;;) {
		old = __atomic_load_n(&napi->state, __ATOMIC_ACQUIRE);
		if (old & BIT(LKPI_NAPI_MISSED)) {

			want = old & ~BIT(LKPI_NAPI_MISSED);
			if (__atomic_compare_exchange_n(&napi->state, &old, want, false, __ATOMIC_ACQ_REL,
							__ATOMIC_ACQUIRE)) {
				if (rt)
					lkpi_waitq_wake(&rt->wake);
				return false;
			}
			continue;
		}
		want = old & ~BIT(LKPI_NAPI_SCHED);
		if (__atomic_compare_exchange_n(&napi->state, &old, want, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
			return true;
	}
}

struct net_device *alloc_netdev_dummy(int sizeof_priv)
{
	size_t priv = sizeof_priv > 0 ? (size_t)sizeof_priv : 0;
	struct net_device *d = (struct net_device *)kzalloc(sizeof(*d) + priv, GFP_KERNEL);

	if (!d)
		return NULL;
	lkpi_snprintf(d->name, sizeof(d->name), "rtw89-dummy");
	d->priv_size = (unsigned int)priv;
	d->priv = priv ? (void *)(d + 1) : NULL;
	return d;
}

void free_netdev(struct net_device *dev)
{
	kfree(dev);
}
