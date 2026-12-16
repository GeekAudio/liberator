/*
 * skb_regress_probe.c
 * RTW89 for macOS
 *
 * One body, compiled twice by run.sh: against the frozen pre-page-pool skb layer (Tests/fixtures/skb_old, -DSKB_PROBE=old_probe) and
 * against the current one (-DSKB_PROBE=new_probe). It runs the linear-skb operations the working RTL8922AE path uses (alloc, put, copy,
 * copy_expand, expand_head, clone, queue) and writes what each leaves behind into a flat record array. skb_regress_selftest.c
 * compares the two arrays field by field. No system header here: see idr_tasklet_selftest.c.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

struct skb_rec {
	unsigned int len, data_len, headroom, tailroom, span, truesize;
	unsigned int cloned, users, data_off;
	unsigned int sum;           /* a position-weighted sum of the payload bytes */
};

static unsigned int sum_bytes(const struct sk_buff *s)
{
	unsigned int h = 0;

	for (unsigned int i = 0; i < s->len; i++)
		h = h * 31u + s->data[i] + 1u;
	return h;
}

static void rec(struct skb_rec *r, const struct sk_buff *s)
{
	if (!s) {
		memset(r, 0xee, sizeof(*r));
		return;
	}
	r->len = s->len;
	r->data_len = s->data_len;
	r->headroom = skb_headroom(s);
	r->tailroom = (unsigned int)skb_tailroom(s);
	r->span = (unsigned int)(s->end - s->head);
	r->truesize = s->truesize;
	r->cloned = s->cloned;
	r->users = refcount_read(&s->users);
	r->data_off = (unsigned int)(s->data - s->head);
	r->sum = sum_bytes(s);
}

static struct sk_buff *fresh(unsigned int size, unsigned int head, unsigned int n, unsigned char seed)
{
	struct sk_buff *s = alloc_skb(size, GFP_KERNEL);
	unsigned char *p;

	if (!s)
		return NULL;
	skb_reserve(s, (int)head);
	p = (unsigned char *)skb_put(s, n);
	for (unsigned int i = 0; i < n; i++)
		p[i] = (unsigned char)(seed + i * 7u);
	return s;
}

int SKB_PROBE(struct skb_rec *out, int max)
{
	static const int ex[][2] = { { -1, -1 }, { 0, 0 }, { 30, 50 }, { 16, -1 }, { -1, 200 } };
	static const int pe[][2] = { { 0, 0 }, { 16, 32 }, { 0, 100 }, { 64, 0 } };
	static const unsigned int shapes[][3] = { { 100, 10, 40 }, { 256, 0, 256 }, { 64, 8, 0 }, { 2000, 32, 1500 } };
	int n = 0;

	for (unsigned int k = 0; k < 4; k++) {
		const unsigned int *sh = shapes[k];
		struct sk_buff *s = fresh(sh[0], sh[1], sh[2], (unsigned char)(k * 11u + 3u));
		struct sk_buff *c;

		rec(&out[n++], s);
		c = skb_copy(s, GFP_KERNEL);
		rec(&out[n++], c);
		kfree_skb(c);
		c = skb_clone(s, GFP_KERNEL);
		rec(&out[n++], c);
		kfree_skb(c);
		for (unsigned int e = 0; e < 5; e++) {
			c = skb_copy_expand(s, ex[e][0], ex[e][1], GFP_KERNEL);
			rec(&out[n++], c);
			kfree_skb(c);
		}
		for (unsigned int e = 0; e < 4; e++) {
			struct sk_buff *t = skb_copy(s, GFP_KERNEL);
			int rc = pskb_expand_head(t, pe[e][0], pe[e][1], GFP_KERNEL);

			rec(&out[n++], t);
			out[n - 1].users = (unsigned int)rc;     /* the return value rides in the spare field */
			kfree_skb(t);
		}
		kfree_skb(s);
	}
	{   /* queue order and ownership */
		struct sk_buff_head q;
		struct sk_buff *a = fresh(64, 0, 4, 1), *b = fresh(64, 0, 5, 2), *c = fresh(64, 0, 6, 3), *x;

		skb_queue_head_init(&q);
		skb_queue_tail(&q, a);
		skb_queue_tail(&q, b);
		skb_queue_head(&q, c);
		out[n].len = skb_queue_len(&q);
		out[n++].sum = 0;
		x = skb_dequeue(&q);
		rec(&out[n++], x);
		kfree_skb(x);
		x = skb_dequeue_tail(&q);
		rec(&out[n++], x);
		skb_unlink(b == x ? a : b, &q);
		kfree_skb(x);
		out[n].len = skb_queue_len(&q);
		out[n++].sum = 0;
		skb_queue_purge(&q);
		out[n].len = skb_queue_len(&q);
		out[n++].sum = 0;
	}
	(void)max;
	return n;
}
