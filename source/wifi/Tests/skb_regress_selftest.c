/*
 * skb_regress_selftest.c
 * RTW89 for macOS
 *
 * The page-pool work rewrote parts of the skb layer (copy, copy_expand, expand_head, release). The RTL8922AE path runs on it, so
 * this compares the current layer with a frozen copy of the old one (Tests/fixtures/skb_old) on the same linear-skb operations,
 * field by field. It also proves the comparison can fail: one record is perturbed and must be seen.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>

extern void say(const char *s);
extern void say_n(const char *s, int n, int f);
extern void *fake_calloc(unsigned long n);

struct skb_rec {
	unsigned int len, data_len, headroom, tailroom, span, truesize;
	unsigned int cloned, users, data_off;
	unsigned int sum;
};
extern int old_probe(struct skb_rec *out, int max);
extern int new_probe(struct skb_rec *out, int max);

const char *lkpi_dev_name(const struct device *d) { (void)d; return "gate"; }
void *lkpi_arena_alloc(size_t n, u64 *handle, dma_addr_t *iova) { *handle = 0; *iova = 0; return fake_calloc(n); }
void lkpi_arena_free(u64 handle) { (void)handle; }

static int failures, checks;
#define CHECK(name, cond) do { checks++; if (!(cond)) { failures++; say("  FAIL: " name); } else say("  ok    " name); } while (0)

static struct skb_rec a[512], b[512];

int main(void)
{
	int na, nb, same = 1, first = -1;

	na = old_probe(a, 512);
	nb = new_probe(b, 512);
	CHECK("both layers ran the same number of operations", na == nb && na > 50);
	for (int i = 0; i < na && i < nb; i++)
		if (memcmp(&a[i], &b[i], sizeof(a[i])) != 0) {
			same = 0;
			if (first < 0)
				first = i;
		}
	CHECK("every record is identical: len, headroom, tailroom, span, truesize, cloned, users, offset, payload", same);
	if (!same) {
		say_n("  first differing record:", first, 0);
	}
	CHECK("the records hold real data (not all zero)", a[0].len == 40 && a[0].sum != 0 && a[1].len == 40);
	{   /* negative control: the comparison must be able to fail */
		struct skb_rec saved = b[3];

		b[3].sum ^= 1u;
		CHECK("a changed payload sum is seen", memcmp(&a[3], &b[3], sizeof(a[3])) != 0);
		b[3] = saved;
		b[5].headroom += 1;
		CHECK("a changed headroom is seen", memcmp(&a[5], &b[5], sizeof(a[5])) != 0);
	}
	say_n("skb_regress_selftest:", checks, failures);
	return failures ? 1 : 0;
}
