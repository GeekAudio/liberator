/*
 * netlink_check.c
 * RTW89 for macOS
 *
 * Compile-only gate for lkpi/netlink.h: the start of mt76's test-mode policy table (testmode.c, v6.14, copied unchanged apart from the
 * attribute enum) must compile, and so must the accessors it is read with. run.sh builds it a second time with -DNO_NETLINK, which
 * pre-defines the header guard; that build must FAIL.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifdef NO_NETLINK
#define LKPI_NETLINK_H
#endif
#include <lkpi/lkpi.h>
#include <net/netlink.h>

enum { MT76_TM_ATTR_UNSPEC, MT76_TM_ATTR_RESET, MT76_TM_ATTR_STATE, MT76_TM_ATTR_TX_COUNT, MT76_TM_ATTR_TX_POWER, MT76_TM_ATTR_DRV_DATA,
       NUM_MT76_TM_ATTRS };

const struct nla_policy mt76_tm_policy[NUM_MT76_TM_ATTRS] = {
	[MT76_TM_ATTR_RESET] = { .type = NLA_FLAG },
	[MT76_TM_ATTR_STATE] = { .type = NLA_U8 },
	[MT76_TM_ATTR_TX_COUNT] = { .type = NLA_U32 },
	[MT76_TM_ATTR_TX_POWER] = { .type = NLA_NESTED },
	[MT76_TM_ATTR_DRV_DATA] = { .type = NLA_NESTED },
};

int tm_use(struct sk_buff *skb, struct nlattr **tb)
{
	struct nlattr *a = nla_nest_start(skb, MT76_TM_ATTR_DRV_DATA);

	if (tb[MT76_TM_ATTR_STATE] && nla_get_u8(tb[MT76_TM_ATTR_STATE]) > 3)
		return -EINVAL;
	if (nla_put_u32(skb, MT76_TM_ATTR_TX_COUNT, 1) || nla_put_u8(skb, MT76_TM_ATTR_STATE, 2))
		return -ENOMEM;
	return nla_nest_end(skb, a);
}
