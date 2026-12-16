/*
 * netlink.h
 * RTW89 for macOS
 *
 * Netlink attribute types and the accessors a wifi driver's test-mode and vendor-command code uses. There is no netlink here: the
 * policy tables compile and the accessors read the attribute header, but nothing delivers a message to the driver.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_NETLINK_H
#define LKPI_NETLINK_H

#include <lkpi/types.h>
#include <lkpi/errno.h>

enum {
	NLA_UNSPEC, NLA_U8, NLA_U16, NLA_U32, NLA_U64, NLA_STRING, NLA_FLAG, NLA_MSECS, NLA_NESTED, NLA_NESTED_ARRAY,
	NLA_NUL_STRING, NLA_BINARY, NLA_S8, NLA_S16, NLA_S32, NLA_S64, NLA_BITFIELD32, NLA_REJECT, NLA_EXACT_LEN, NLA_MIN_LEN,
	__NLA_TYPE_MAX,
};
#define NLA_TYPE_MAX (__NLA_TYPE_MAX - 1)

enum nla_policy_validation {
	NLA_VALIDATE_NONE, NLA_VALIDATE_RANGE, NLA_VALIDATE_RANGE_WARN_TOO_LONG, NLA_VALIDATE_MIN, NLA_VALIDATE_MAX,
	NLA_VALIDATE_MASK, NLA_VALIDATE_RANGE_PTR, NLA_VALIDATE_FUNCTION,
};

struct sk_buff;
struct nlattr { u16 nla_len; u16 nla_type; };
struct netlink_callback;
struct netlink_ext_ack;

struct netlink_range_validation { u64 min, max; };
struct netlink_range_validation_signed { s64 min, max; };

struct nla_policy {
	u8 type;
	u8 validation_type;
	u16 len;
	union {
		u16 strict_start_type;
		const u32 bitfield32_valid;
		const u32 mask;
		const char *reject_message;
		const struct nla_policy *nested_policy;
		const struct netlink_range_validation *range;
		const struct netlink_range_validation_signed *range_signed;
		struct { s16 min, max; };
		int (*validate)(const struct nlattr *attr, struct netlink_ext_ack *extack);
	};
};

#define NLA_HDRLEN ((int)(((sizeof(struct nlattr) + 3) & ~3)))
static inline int nla_len(const struct nlattr *nla) { return nla->nla_len - NLA_HDRLEN; }
static inline void *nla_data(const struct nlattr *nla) { return (char *)nla + NLA_HDRLEN; }
static inline int nla_type(const struct nlattr *nla) { return nla->nla_type & 0x3fff; }
static inline u8 nla_get_u8(const struct nlattr *nla) { return *(u8 *)nla_data(nla); }
static inline u16 nla_get_u16(const struct nlattr *nla) { return *(u16 *)nla_data(nla); }
static inline u32 nla_get_u32(const struct nlattr *nla) { return *(u32 *)nla_data(nla); }
static inline u64 nla_get_u64(const struct nlattr *nla) { u64 v; memcpy(&v, nla_data(nla), sizeof(v)); return v; }
static inline s8 nla_get_s8(const struct nlattr *nla) { return *(s8 *)nla_data(nla); }
static inline s32 nla_get_s32(const struct nlattr *nla) { return *(s32 *)nla_data(nla); }
static inline bool nla_get_flag(const struct nlattr *nla) { return nla != NULL; }

/* message building and parsing: no message exists here, so these report that */
int nla_put(struct sk_buff *skb, int attrtype, int attrlen, const void *data);
int nla_put_u8(struct sk_buff *skb, int attrtype, u8 value);
int nla_put_u16(struct sk_buff *skb, int attrtype, u16 value);
int nla_put_u32(struct sk_buff *skb, int attrtype, u32 value);
int nla_put_u64_64bit(struct sk_buff *skb, int attrtype, u64 value, int padattr);
#define nla_put_u64(skb, attrtype, value) nla_put_u64_64bit((skb), (attrtype), (value), 0)
int nla_put_flag(struct sk_buff *skb, int attrtype);
struct nlattr *nla_nest_start(struct sk_buff *skb, int attrtype);
#define nla_nest_start_noflag nla_nest_start
int nla_nest_end(struct sk_buff *skb, struct nlattr *start);
void nla_nest_cancel(struct sk_buff *skb, struct nlattr *start);
int nla_parse_nested(struct nlattr *tb[], int maxtype, const struct nlattr *nla, const struct nla_policy *policy,
		     struct netlink_ext_ack *extack);
#define nla_parse_nested_deprecated nla_parse_nested
int nla_parse_deprecated(struct nlattr *tb[], int maxtype, const struct nlattr *head, int len, const struct nla_policy *policy,
		       struct netlink_ext_ack *extack);
#define nla_for_each_nested(pos, nla, rem) for ((pos) = NULL, (rem) = 0; (pos) != NULL && (nla) != NULL; )

#define NLA_POLICY_MIN(tp, _min) { .type = (tp), .validation_type = NLA_VALIDATE_MIN, .min = (_min) }
#define NLA_POLICY_MAX(tp, _max) { .type = (tp), .validation_type = NLA_VALIDATE_MAX, .max = (_max) }
#define NLA_POLICY_RANGE(tp, _min, _max) { .type = (tp), .validation_type = NLA_VALIDATE_RANGE, .min = (_min), .max = (_max) }
#define NLA_POLICY_EXACT_LEN(_len) { .type = NLA_EXACT_LEN, .len = (_len) }
#define NLA_POLICY_MIN_LEN(_len) { .type = NLA_MIN_LEN, .len = (_len) }
#define NLA_POLICY_NESTED(policy) { .type = NLA_NESTED, .validation_type = NLA_VALIDATE_NONE, .nested_policy = (policy) }
#define NLA_POLICY_NESTED_ARRAY(policy) { .type = NLA_NESTED_ARRAY, .validation_type = NLA_VALIDATE_NONE, .nested_policy = (policy) }

#endif
