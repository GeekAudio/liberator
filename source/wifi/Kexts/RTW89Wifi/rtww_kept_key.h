/* Which key a join gets when the request carries none. Plain C so that a test can run it outside the kernel.
 *
 * A key the system hands down ahead of a join has no network name with it. It belongs to the first network joined
 * after it arrived, and to that one only: a join to any other name, or a join with an empty name, gets no key. */
#pragma once
#include <stdint.h>
#include <string.h>

struct rtww_kept_key {
	uint32_t key_len;        /* 0 = nothing kept */
	uint32_t ssid_len;
	uint8_t  ssid[32];
	uint8_t  bound;          /* the kept key has been given a network name */
};

static inline void rtww_kept_key_fresh(struct rtww_kept_key *k, uint32_t key_len)
{
	memset(k, 0, sizeof(*k));
	k->key_len = key_len;
}

/* 1 when the kept key may go into a join to this network (and it is bound to it from now on), 0 when it may not. */
static inline int rtww_kept_key_for(struct rtww_kept_key *k, const uint8_t *ssid, uint32_t ssid_len, uint32_t key_max)
{
	if (k->key_len == 0 || k->key_len > key_max || ssid_len == 0 || ssid_len > sizeof(k->ssid)) return 0;
	if (k->bound) return k->ssid_len == ssid_len && memcmp(k->ssid, ssid, ssid_len) == 0;
	memcpy(k->ssid, ssid, ssid_len);
	k->ssid_len = ssid_len;
	k->bound = 1;
	return 1;
}
