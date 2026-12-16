/*
 * rtw89d_main.c
 * RTW89 for macOS
 *
 * rtw89d: the radio daemon that runs the rtw89 driver behind RTW89Legacy.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <IOKit/IOKitLib.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <lkpi/host.h>
#include "lkpi_up.h"
#include "awdl/rtwl_awdl.h"

/* Test and fallback switches. They change what the daemon offers on the air and how much it logs, and the daemon runs
 * as root, so they are taken only from a place an ordinary user cannot write: files in RTW89D_SWITCH_DIR, which must
 * itself be a real directory owned by root and writable by root only. A switch must be a regular file owned by root,
 * not writable by group or others, and is never followed through a symbolic link. Anything else reads as "absent".
 *   big-frames   offer the chip's large frame limits        no-vht      associate without VHT
 *   auth-delay   ms to wait before a 5/6 GHz authentication join-dbg    hex rtw89 debug mask, joins only
 *   scan-dump    log each scan record handed to the kernel
 *   target-override  aa:bb:cc:dd:ee:ff - test control: joins are aimed at this address, which must be a locally
 *                administered, individual address (it cannot belong to a real device), and so cannot succeed
 * (They were files in the shared temporary folder, which every user can write.) */
#define RTW89D_SWITCH_DIR "/var/db/rtw89d"
static int switch_open(const char *name) {
	struct stat st; char path[128];
	if (lstat(RTW89D_SWITCH_DIR, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 0 || (st.st_mode & (S_IWGRP | S_IWOTH))) return -1;
	if (snprintf(path, sizeof(path), RTW89D_SWITCH_DIR "/%s", name) >= (int)sizeof(path)) return -1;
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) return -1;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & (S_IWGRP | S_IWOTH))) { close(fd); return -1; }
	return fd;
}
static int switch_on(const char *name) { int fd = switch_open(name); if (fd < 0) return 0; close(fd); return 1; }
/* the switch's first 31 characters, or 0 when absent or empty */
static int switch_text(const char *name, char out[32]) {
	int fd = switch_open(name); if (fd < 0) return 0;
	ssize_t n = read(fd, out, 31); close(fd);
	if (n <= 0) return 0;
	out[n] = 0; return 1;
}

extern unsigned int rtw89_debug_mask;

#define RTWL_CMD_NONE 0
#define RTWL_CMD_SCAN 1
#define RTWL_CMD_ASSOC 2
#define RTWL_CMD_DISASSOC 3
struct rtwl_assoc { uint32_t seq; uint32_t raw_len; uint8_t raw[0x210]; uint32_t key_len; uint8_t key_raw[0x80]; };
struct rtwl_link  { uint32_t up; uint8_t bssid[6]; uint16_t channel; uint16_t chflags; int16_t rssi; uint32_t rate_mbps;
                    uint8_t ssid_len; uint8_t ssid[32]; uint8_t pad[3]; uint8_t mac[6]; uint8_t pad2[2]; };
_Static_assert(sizeof(struct rtwl_assoc) == 0x29c, "rtwl_assoc ABI");
_Static_assert(sizeof(struct rtwl_link) == 64, "rtwl_link ABI");
struct rtwl_cmd { uint32_t cmd; uint32_t seq; uint8_t ssid_len; uint8_t ssid[32]; uint8_t pad[3]; };
struct rtwl_bss_rec {
	uint8_t bssid[6]; uint8_t ssid_len; uint8_t nrates; uint8_t ssid[32];
	uint16_t channel; uint16_t chflags; int16_t rssi; int16_t noise; uint16_t beacon_int; uint16_t cap;
	uint8_t rates[15]; uint8_t pad; uint16_t ie_len; uint8_t ie[1024];
};
_Static_assert(sizeof(struct rtwl_cmd) == 44, "rtwl_cmd ABI");
_Static_assert(sizeof(struct rtwl_bss_rec) == 1094, "rtwl_bss_rec ABI");

static int freq2chan(int f) { return f >= 5000 ? (f - 5000) / 5 : f == 2484 ? 14 : f >= 2407 ? (f - 2407) / 5 : 0; }

static void to_rec(const struct lkpi_up_bss *b, struct rtwl_bss_rec *r)
{
	memset(r, 0, sizeof(*r));
	memcpy(r->bssid, b->bssid, 6);
	r->ssid_len = b->ssid_len > 32 ? 32 : b->ssid_len; memcpy(r->ssid, b->ssid, r->ssid_len);
	int ch = b->ie_channel ? b->ie_channel : freq2chan(b->freq);
	r->channel = (uint16_t)ch;
	r->chflags = (uint16_t)(((b->freq && b->freq < 3000) || (!b->freq && ch <= 14) ? 0x8 : 0x10) | 0x2);
	r->rssi = (int16_t)(b->has_signal ? b->best_signal : -100); r->noise = -95;
	r->beacon_int = (uint16_t)(b->beacon_int ? b->beacon_int : 100);
	r->cap = (uint16_t)(0x1 | (b->sec.privacy ? 0x10 : 0));
	static const uint8_t r24[] = { 1, 2, 5, 11, 6, 9, 12, 18, 24, 36, 48, 54 }, r5[] = { 6, 9, 12, 18, 24, 36, 48, 54 };
	const uint8_t *rs = (r->chflags & 0x8) ? r24 : r5; int nr = (r->chflags & 0x8) ? 12 : 8;
	r->nrates = (uint8_t)nr; memcpy(r->rates, rs, (size_t)nr);
	uint8_t *p = r->ie;
	*p++ = 0; *p++ = r->ssid_len; memcpy(p, r->ssid, r->ssid_len); p += r->ssid_len;
	if (b->ds_channel) { *p++ = 3; *p++ = 1; *p++ = (uint8_t)b->ds_channel; }
	if (b->has_ht_cap) { *p++ = 45; *p++ = UP_HT_CAP_LEN; memcpy(p, b->ht_cap, UP_HT_CAP_LEN); p += UP_HT_CAP_LEN; }
	if (b->sec.has_rsn && b->sec.rsn_len > 0 && b->sec.rsn_len == b->sec.rsn_len_full) {
		*p++ = 48; *p++ = (uint8_t)b->sec.rsn_len; memcpy(p, b->sec.rsn, (size_t)b->sec.rsn_len); p += b->sec.rsn_len;
	}
	r->ie_len = (uint16_t)(p - r->ie);
}

static io_connect_t g_kc;
static struct rtwl_link g_link;
static void l2_link_up(void *ctx, const unsigned char *bssid, int channel, int freq)
{
	(void)ctx;
	memcpy(g_link.bssid, bssid, 6); g_link.channel = (uint16_t)channel;
	g_link.chflags = (uint16_t)((freq && freq < 3000 ? 0x8 : 0x10) | 0x2); g_link.rssi = -50; g_link.rate_mbps = 144; g_link.up = 1;
	kern_return_t kr = IOConnectCallStructMethod(g_kc, 4, &g_link, sizeof(g_link), NULL, NULL);
	fprintf(stderr, "rtw89d child: LINK up -> kernel 0x%x (ch %d)\n", kr, channel);
}
static int l2_tx_pop(void *ctx, unsigned char *f, unsigned cap)
{
	(void)ctx; size_t n = cap;
	if (IOConnectCallStructMethod(g_kc, 5, NULL, 0, f, &n) != KERN_SUCCESS) return -1;
	return (int)n;
}
static int l2_rx_push(void *ctx, const unsigned char *f, unsigned len)
{
	(void)ctx; return IOConnectCallStructMethod(g_kc, 6, f, len, NULL, NULL) == KERN_SUCCESS ? 0 : -1;
}

/*
 * awdl0's traffic and state, to and from the kernel extension. The radio side of AWDL lives in the station layer
 * (rt/up/lkpi_up_awdl.c); these five are only the window to RTW89Legacy, one item per call as the contract says.
 */
static int l2_awdl_pop(void *ctx, struct rtwl_awdl_msg *msg)
{
	size_t n = sizeof(*msg);

	(void)ctx;
	memset(msg, 0, sizeof(*msg));
	if (IOConnectCallStructMethod(g_kc, RTWL_AWDL_SEL_POP, NULL, 0, msg, &n) != KERN_SUCCESS)
		return -1;
	return msg->kind == RTWL_AWDL_K_NONE ? 0 : 1;
}
static int l2_awdl_tx_pop(void *ctx, unsigned char *f, unsigned cap)
{
	struct rtwl_awdl_tx t;
	size_t n = sizeof(t);

	(void)ctx;
	memset(&t, 0, sizeof(t));
	if (IOConnectCallStructMethod(g_kc, RTWL_AWDL_SEL_TX_POP, NULL, 0, &t, &n) != KERN_SUCCESS)
		return -1;
	if (t.len == 0)
		return 0;
	if (t.len > sizeof(t.frame) || t.len > cap)
		return -1;		/* a length the kernel cannot have produced: never copied */
	memcpy(f, t.frame, t.len);
	return (int)t.len;
}
static int l2_awdl_rx_af(void *ctx, const struct rtwl_awdl_af *af)
{
	(void)ctx;
	return IOConnectCallStructMethod(g_kc, RTWL_AWDL_SEL_RX_AF, af, sizeof(*af), NULL, NULL) == KERN_SUCCESS ? 0 : -1;
}
static int l2_awdl_rx_data(void *ctx, const unsigned char *eth, unsigned len)
{
	(void)ctx;
	return IOConnectCallStructMethod(g_kc, RTWL_AWDL_SEL_RX_DATA, eth, len, NULL, NULL) == KERN_SUCCESS ? 0 : -1;
}
static int l2_awdl_event(void *ctx, unsigned int msg, const void *data, unsigned len)
{
	struct rtwl_awdl_evt e;

	(void)ctx;
	if (len > sizeof(e.data))
		return -1;
	memset(&e, 0, sizeof(e));
	e.msg = msg;
	e.len = len;
	if (len > 0)
		memcpy(e.data, data, len);
	return IOConnectCallStructMethod(g_kc, RTWL_AWDL_SEL_EVENT, &e, sizeof(e), NULL, NULL) == KERN_SUCCESS ? 0 : -1;
}

static const struct lkpi_up_l2_ops g_ops = { NULL, l2_link_up, l2_tx_pop, l2_rx_push,
    l2_awdl_pop, l2_awdl_tx_pop, l2_awdl_rx_af, l2_awdl_rx_data, l2_awdl_event };
/* RTW89Ether carries frames and nothing else: it has no selectors for the peer-to-peer engine, so the engine is
   given no way to call them and stays off. */
static const struct lkpi_up_l2_ops g_ops_ether = { NULL, l2_link_up, l2_tx_pop, l2_rx_push, NULL, NULL, NULL, NULL, NULL };

/* The kernel side is one of two drivers that speak the same seven selectors: RTW89Legacy (a Wi-Fi interface, where
   Apple's older Wi-Fi family is installed) or RTW89Ether (a plain Ethernet interface, where it is not). RTW89Wifi,
   the client of the Wi-Fi family macOS 27 ships, speaks them too and, like RTW89Ether, has no selectors for the
   peer-to-peer engine. */
static int g_ether, g_native;
static io_service_t kernel_service(void)
{
	io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("RTW89Wifi"));
	g_ether = s != 0; g_native = s != 0;
	if (!s) s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("RTW89Legacy"));
	if (!s) { s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("RTW89Ether")); g_ether = s != 0; }
	return s;
}

static int pick_key(const struct rtwl_assoc *a, char *out, size_t cap, const char **src)
{
	struct { const uint8_t *k; uint32_t len, cipher; const char *name; } c[2];
	memcpy(&c[0].len, a->key_raw + 4, 4); memcpy(&c[0].cipher, a->key_raw + 8, 4); c[0].k = a->key_raw + 0x10; c[0].name = "CIPHER_KEY";
	memcpy(&c[1].len, a->raw + 0x3C, 4); memcpy(&c[1].cipher, a->raw + 0x40, 4); c[1].k = a->raw + 0x48; c[1].name = "ASSOCIATE.ad_key";
	for (int i = 0; i < 2; i++) {
		fprintf(stderr, "rtw89d: key candidate %s: len %u cipher %u\n", c[i].name, c[i].len, c[i].cipher);
		if (c[i].len == 32) {
			for (int b = 0; b < 32 && 2 * b + 2 < (int)cap; b++) snprintf(out + 2 * b, 3, "%02x", c[i].k[b]);
			*src = c[i].name; return 64;
		}
		if (c[i].len >= 8 && c[i].len <= 63 && c[i].len < cap) {
			memcpy(out, c[i].k, c[i].len); out[c[i].len] = 0; *src = c[i].name; return (int)c[i].len;
		}
	}
	return 0;
}

static void read_chip_mac(uint8_t mac[6])
{
	io_service_t b = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("RTW89Bridge"));
	if (!b) return;
	CFTypeRef v = IORegistryEntryCreateCFProperty(b, CFSTR("rtwb-mac"), kCFAllocatorDefault, 0);
	if (v && CFGetTypeID(v) == CFDataGetTypeID() && CFDataGetLength(v) == 6) CFDataGetBytes(v, CFRangeMake(0, 6), mac);
	if (v) CFRelease(v);
	IOObjectRelease(b);
}

static struct rtwl_bss_rec g_cache[64]; static int g_ncache;
/* The join's options from the system's ASSOCIATE request; -1 (and the link reported down) when it names no network
   or carries no key. Shared by the one-shot join process and the resident worker. */
static int join_prepare(const struct rtwl_assoc *a, struct lkpi_up_opts *op)
{
	struct lkpi_up_opts o; char key[80]; const char *src = "none";
	memset(&o, 0, sizeof(o)); memset(&g_link, 0, sizeof(g_link));
	uint32_t sl; memcpy(&sl, a->raw + 0xC, 4); if (sl > 32) sl = 32;
	g_link.ssid_len = (uint8_t)sl; memcpy(g_link.ssid, a->raw + 0x10, sl);
	read_chip_mac(g_link.mac);
	int kl = pick_key(a, key, sizeof(key), &src);
	fprintf(stderr, "rtw89d child: join \"%.*s\" key from %s (%d octets)\n", (int)sl, (const char *)g_link.ssid, src, kl);
	if (sl == 0 || kl == 0) { struct rtwl_link d = { 0 }; IOConnectCallStructMethod(g_kc, 4, &d, sizeof(d), NULL, NULL); return -1; }
	o.active = 1; o.join = 1; o.join_ssid_len = (int)sl; memcpy(o.join_ssid, g_link.ssid, sl);
	o.assoc = 1; o.ht = 1; o.wpa = 1; o.psk_len = kl; memcpy(o.psk, key, (size_t)kl); memset(key, 0, sizeof(key));
	o.l2 = g_ether ? &g_ops_ether : &g_ops;
	o.service = 1;	/* keep the key session: the L2 pump answers rekeys */
	static const uint8_t zero[6] = { 0 };
	if (memcmp(a->raw + 0x30, zero, 6) != 0) {
		lkpi_up_pick_pin(a->raw + 0x30);
		/* The last scan knows the picked network's channel: the join scan visits only that one. */
		for (int i = 0; i < g_ncache; i++)
			if (!memcmp(g_cache[i].bssid, a->raw + 0x30, 6)) {
				unsigned ch = g_cache[i].channel;
				o.scan_freq = (g_cache[i].chflags & 0x8) ? (ch == 14 ? 2484 : 2407 + 5 * ch) : 5000 + 5 * ch;
				fprintf(stderr, "rtw89d child: join scan on channel %u (%u MHz) only\n", ch, o.scan_freq);
				break;
			}
	}
	/* The system asks for a per-network private address. The chip's receive filter is programmed from its own
	 * address, so a station address it was never told about makes the access point's replies invisible: the join
	 * then times out with no authentication or association response. RTW89D_CHIP_MAC=1 keeps the chip's address. */
	if (g_native && !getenv("RTW89D_CHIP_MAC")) memcpy(o.sta_addr, a->raw + 0x200, 6);
	rtw89_debug_mask = 0;
	/* The join-dbg switch holding a hex rtw89 debug mask turns the chip driver's own log on for joins only
	 * (TXRX 0x1, RFK 0x2, HW_SCAN 0x8000, CHAN 0x100000); absent = off. A file because launchd starts us. */
	/* VHT 80 MHz and small frames are the defaults (measured on two 5 GHz BSSIDs: 0 / 5.8 MB/s at
	 * HT20 with large frames offered -> 21.8 / 12.7 MB/s at VHT80 with 3839/3895-octet limits; with large frames
	 * offered bulk receive stalls while ping works). The no-vht and big-frames switches undo them. */
	{ extern int lkpi_up_small_frames; lkpi_up_small_frames = !switch_on("big-frames"); }
	{ extern int lkpi_up_vht_enable; lkpi_up_vht_enable = !switch_on("no-vht"); }
	{ extern unsigned int lkpi_up_auth_settle_ms; char t[32]; unsigned int ms = 0;
	  if (switch_text("auth-delay", t) && sscanf(t, "%u", &ms) == 1 && ms <= 5000) lkpi_up_auth_settle_ms = ms; }
	{ char t[32]; unsigned long m = 0;
	  if (switch_text("join-dbg", t) && sscanf(t, "%lx", &m) == 1) rtw89_debug_mask = (unsigned int)m; }
	{ char t[32]; unsigned int b[6]; lkpi_up_target_override_on = 0;
	  if (switch_text("target-override", t)) {
		/* second-lowest bit of the first octet set = locally administered, lowest clear = one station */
		if (sscanf(t, "%2x:%2x:%2x:%2x:%2x:%2x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6 && (b[0] & 3) == 2) {
			for (int i = 0; i < 6; i++) lkpi_up_target_override[i] = (unsigned char)b[i];
			lkpi_up_target_override_on = 1;
			fprintf(stderr, "rtw89d child: TEST CONTROL ACTIVE (" RTW89D_SWITCH_DIR "/target-override): this join is aimed at an address that does not exist and will fail\n");
		} else
			fprintf(stderr, "rtw89d child: " RTW89D_SWITCH_DIR "/target-override ignored: not a locally administered individual address\n");
	  } }
	*op = o; memset(&o, 0, sizeof(o));
	return 0;
}

static void join_child(const struct rtwl_assoc *a)
{
	struct lkpi_up_opts o; struct lkpi_up_result res;
	lkpi_host_service_arm();   /* before the chip is touched: a stop request always ends in the teardown */
	io_service_t s = kernel_service();
	if (!s || IOServiceOpen(s, mach_task_self(), 0, &g_kc) != KERN_SUCCESS) _exit(4);
	if (join_prepare(a, &o) != 0) _exit(5);
	int rc = lkpi_up_run(&o, &res);
	memset(o.psk, 0, sizeof(o.psk));
	struct rtwl_link d = { 0 }; IOConnectCallStructMethod(g_kc, 4, &d, sizeof(d), NULL, NULL);
	fprintf(stderr, "rtw89d child: join ended rc %d\n", rc);
	_exit(rc == 0 ? 0 : 3);
}

static void scan_child(int wfd)
{
	struct lkpi_up_opts o; struct lkpi_up_result res; struct lkpi_up_bss b; struct rtwl_bss_rec rec;
	lkpi_host_service_arm();
	memset(&o, 0, sizeof(o)); o.active = 1;
	rtw89_debug_mask = 0;
	int rc = lkpi_up_run(&o, &res);
	int n = lkpi_up_bss_count();
	for (int i = 0; i < n; i++)
		if (lkpi_up_bss_get(i, &b) == 0 && !b.hidden) { to_rec(&b, &rec); if (write(wfd, &rec, sizeof(rec)) != (ssize_t)sizeof(rec)) break; }
	fprintf(stderr, "rtw89d child: scan rc %d, %d BSS\n", rc, n);
	_exit(rc == 0 ? 0 : 3);
}

static pid_t g_join = 0;

static int replay_cache(io_connect_t c)
{
	for (int i = 0; i < g_ncache; i++) IOConnectCallStructMethod(c, 1, &g_cache[i], sizeof(g_cache[i]), NULL, NULL);
	IOConnectCallScalarMethod(c, 2, NULL, 0, NULL, NULL);
	return g_ncache;
}

/* Stop a worker the way its teardown expects: ask, wait, and force only when it does not answer. A worker that dies by a
 * signal skips the teardown, so the chip keeps its DMA on with that worker's ring addresses; the bridge parks that memory,
 * but a clean exit is what leaves the chip quiet. */
static void stop_child(pid_t pid, int grace_s)
{
	kill(pid, SIGTERM);
	for (int i = 0; i < grace_s * 10; i++) {
		if (waitpid(pid, NULL, WNOHANG) == pid) return;
		usleep(100000);
	}
	fprintf(stderr, "rtw89d: child %d did not stop within %d s of SIGTERM - SIGKILL\n", (int)pid, grace_s);
	kill(pid, SIGKILL);
	waitpid(pid, NULL, 0);
}

/*
 * The resident worker: one process keeps the chip started and serves every scan and join, so no request pays the
 * chip's cold start, and moving to another network ends the link without powering the chip down. Its pipes carry
 * commands in and results out; SIGUSR1 ends its current link and keeps it serving; SIGTERM ends it through the
 * radio's teardown. When it cannot start or stops answering, the daemon goes back to a process per request (the
 * no-resident switch forces that).
 */
#define RW_SCAN 1
#define RW_JOIN 2
#define RW_REC 1
#define RW_SCAN_END 2
#define RW_JOIN_END 3
#define RW_READY 4
struct rw_cmd { uint32_t kind; struct rtwl_assoc a; };
struct rw_msg { uint32_t type; int32_t rc; };
static pid_t g_worker; static int g_wcmd = -1, g_wres = -1, g_worker_joining;
static time_t g_worker_used;	/* last request; an idle worker powers the chip down after RW_IDLE_S (Wi-Fi turned off) */
#define RW_IDLE_S 120

/* all of len or -1; an interrupted read goes on unless the worker was told to end itself */
static ssize_t rw_read_full(int fd, void *buf, size_t len, int worker_side)
{
	size_t got = 0;
	while (got < len) {
		ssize_t k = read(fd, (char *)buf + got, len - got);
		if (k > 0) { got += (size_t)k; continue; }
		if (k < 0 && errno == EINTR && !(worker_side && lkpi_host_service_hard_stop())) continue;
		return -1;
	}
	return (ssize_t)got;
}
static int rw_write_full(int fd, const void *buf, size_t len)
{
	size_t put = 0;
	while (put < len) {
		ssize_t k = write(fd, (const char *)buf + put, len - put);
		if (k > 0) { put += (size_t)k; continue; }
		if (k < 0 && errno == EINTR) continue;
		return -1;
	}
	return 0;
}
/* parent side: wait up to ms for the result pipe to have data */
static int rw_wait(int ms)
{
	struct timeval tv = { ms / 1000, (ms % 1000) * 1000 }; fd_set r;
	FD_ZERO(&r); FD_SET(g_wres, &r);
	return select(g_wres + 1, &r, NULL, NULL, &tv) > 0;
}

static void worker_scan(int rfd)
{
	struct lkpi_up_opts o; struct lkpi_up_result res; struct lkpi_up_bss b; struct rtwl_bss_rec rec;
	struct rw_msg m = { RW_REC, 0 };
	memset(&o, 0, sizeof(o)); o.active = 1;
	rtw89_debug_mask = 0;
	int rc = lkpi_up_res_request(&o, &res);
	int n = lkpi_up_bss_count();
	g_ncache = 0;
	for (int i = 0; i < n; i++)
		if (lkpi_up_bss_get(i, &b) == 0 && !b.hidden) {
			to_rec(&b, &rec);
			if (g_ncache < 64) g_cache[g_ncache++] = rec;	/* the worker's own copy picks a join's channel */
			if (rw_write_full(rfd, &m, sizeof(m)) || rw_write_full(rfd, &rec, sizeof(rec))) break;
		}
	fprintf(stderr, "rtw89d worker: scan rc %d, %d BSS\n", rc, n);
	m.type = RW_SCAN_END; m.rc = rc;
	rw_write_full(rfd, &m, sizeof(m));
}

static int worker_join(struct rtwl_assoc *a)
{
	struct lkpi_up_opts o; struct lkpi_up_result res;
	if (join_prepare(a, &o) != 0) return -EINVAL;
	int rc = lkpi_up_res_request(&o, &res);
	memset(o.psk, 0, sizeof(o.psk));
	struct rtwl_link d = { 0 }; IOConnectCallStructMethod(g_kc, 4, &d, sizeof(d), NULL, NULL);
	fprintf(stderr, "rtw89d worker: join ended rc %d (join %d)\n", rc, res.join_rc);
	return rc;
}

static void worker_main(int cfd, int rfd)
{
	struct lkpi_up_result res; struct rw_msg m = { RW_READY, 0 }; struct rw_cmd c;
	signal(SIGPIPE, SIG_IGN);	/* a supervisor that died closes our pipes: a write must fail, not end us before the teardown */
	lkpi_host_service_arm();   /* before the chip is touched: a stop request always ends in the teardown */
	io_service_t s = kernel_service();
	if (!s || IOServiceOpen(s, mach_task_self(), 0, &g_kc) != KERN_SUCCESS) _exit(4);
	struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
	m.rc = lkpi_up_res_open(&res);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	fprintf(stderr, "rtw89d worker: radio open rc %d in %ld ms\n", m.rc,
	    (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000));
	if (rw_write_full(rfd, &m, sizeof(m)) || m.rc != 0) { if (m.rc == 0) lkpi_up_res_close(); _exit(3); }
	for (;;) {
		if (rw_read_full(cfd, &c, sizeof(c), 1) != (ssize_t)sizeof(c)) break;	/* supervisor gone, or told to end */
		if (lkpi_host_service_hard_stop()) break;
		lkpi_host_service_clear_soft();
		int rc = 0;
		if (c.kind == RW_SCAN) worker_scan(rfd);
		else if (c.kind == RW_JOIN) {
			rc = worker_join(&c.a);
			m.type = RW_JOIN_END; m.rc = rc;
			if (rw_write_full(rfd, &m, sizeof(m))) { memset(&c, 0, sizeof(c)); break; }
		}
		memset(&c, 0, sizeof(c));
		if (rc == -EIO || lkpi_host_service_hard_stop()) break;
	}
	memset(&c, 0, sizeof(c));
	lkpi_up_res_close();
	fprintf(stderr, "rtw89d worker: radio closed\n");
	_exit(0);
}

static void worker_end(const char *why)
{
	if (g_worker <= 0) return;
	printf("rtw89d: resident worker %d ended: %s\n", (int)g_worker, why);
	close(g_wcmd); g_wcmd = -1;	/* an idle worker sees its command pipe close and tears down */
	stop_child(g_worker, 15);
	close(g_wres); g_wres = -1;
	g_worker = 0; g_worker_joining = 0;
}

/* 1 when a resident worker is serving; 0 = use a process per request */
static int worker_up(void)
{
	if (g_worker > 0) {
		if (waitpid(g_worker, NULL, WNOHANG) != g_worker) return 1;
		printf("rtw89d: resident worker %d exited\n", (int)g_worker);
		close(g_wcmd); close(g_wres); g_wcmd = g_wres = -1; g_worker = 0; g_worker_joining = 0;
	}
	if (switch_on("no-resident")) return 0;
	static time_t last_fail;
	if (last_fail && time(NULL) - last_fail < 60) return 0;	/* a worker that just failed is not restarted in a loop */
	int cp[2], rp[2];
	if (pipe(cp) != 0) return 0;
	if (pipe(rp) != 0) { close(cp[0]); close(cp[1]); return 0; }
	pid_t pid = fork();
	if (pid < 0) { close(cp[0]); close(cp[1]); close(rp[0]); close(rp[1]); return 0; }
	if (pid == 0) { close(cp[1]); close(rp[0]); worker_main(cp[0], rp[1]); }
	close(cp[0]); close(rp[1]);
	g_worker = pid; g_wcmd = cp[1]; g_wres = rp[0];
	struct rw_msg m;
	if (!rw_wait(20000) || rw_read_full(g_wres, &m, sizeof(m), 0) != (ssize_t)sizeof(m) || m.type != RW_READY || m.rc != 0) {
		worker_end("the radio did not open");
		last_fail = time(NULL);
		return 0;
	}
	g_worker_used = time(NULL);
	printf("rtw89d: resident worker %d serving\n", (int)pid);
	return 1;
}

/* the worker's link ended by itself: take the message so the next request finds it idle */
static void worker_poll(void)
{
	if (g_worker <= 0 || !g_worker_joining) return;
	if (!rw_wait(0)) return;
	struct rw_msg m;
	if (rw_read_full(g_wres, &m, sizeof(m), 0) != (ssize_t)sizeof(m)) { worker_end("result pipe closed"); return; }
	if (m.type == RW_JOIN_END) { g_worker_joining = 0; printf("rtw89d: resident link ended rc %d\n", m.rc); }
}

/* end the worker's current link and wait for it to say so; 0 when it is idle again */
static int worker_leave(void)
{
	if (g_worker <= 0 || !g_worker_joining) return 0;
	kill(g_worker, SIGUSR1);
	for (int i = 0; i < 150; i++) {
		if (rw_wait(100)) {
			struct rw_msg m;
			if (rw_read_full(g_wres, &m, sizeof(m), 0) != (ssize_t)sizeof(m)) break;
			if (m.type == RW_JOIN_END) { g_worker_joining = 0; return 0; }
		}
	}
	worker_end("its link did not end within 15 s of being asked");
	return -1;
}

static int worker_join_start(const struct rtwl_assoc *a)
{
	g_worker_used = time(NULL);
	struct rw_cmd c; memset(&c, 0, sizeof(c));
	c.kind = RW_JOIN; c.a = *a;
	int rc = rw_write_full(g_wcmd, &c, sizeof(c));
	memset(&c, 0, sizeof(c));
	if (rc) { worker_end("command pipe closed"); return -1; }
	g_worker_joining = 1;
	return 0;
}

/* a scan through the worker: records to the kernel and the cache; -1 = the worker failed (it is ended) */
static int worker_scan_req(io_connect_t c)
{
	struct rw_cmd cmd; memset(&cmd, 0, sizeof(cmd)); cmd.kind = RW_SCAN;
	g_worker_used = time(NULL);
	if (rw_write_full(g_wcmd, &cmd, sizeof(cmd))) { worker_end("command pipe closed"); return -1; }
	g_ncache = 0; int sent = 0; time_t t0 = time(NULL);
	for (;;) {
		if (!rw_wait(1000)) {
			if (time(NULL) - t0 > 45) { worker_end("scan did not finish in 45 s"); return -1; }
			continue;
		}
		struct rw_msg m; struct rtwl_bss_rec rec;
		if (rw_read_full(g_wres, &m, sizeof(m), 0) != (ssize_t)sizeof(m)) { worker_end("result pipe closed"); return -1; }
		if (m.type == RW_SCAN_END) break;
		if (m.type != RW_REC || rw_read_full(g_wres, &rec, sizeof(rec), 0) != (ssize_t)sizeof(rec)) { worker_end("bad result"); return -1; }
		if (IOConnectCallStructMethod(c, 1, &rec, sizeof(rec), NULL, NULL) == KERN_SUCCESS) sent++;
		if (switch_on("scan-dump"))
			printf("rtw89d: rec %02x:%02x:%02x ch %u flags 0x%x rssi %d ssid_len %u\n", rec.bssid[3], rec.bssid[4], rec.bssid[5],
			    rec.channel, rec.chflags, rec.rssi, rec.ssid_len);
		if (g_ncache < 64) g_cache[g_ncache++] = rec;
	}
	IOConnectCallScalarMethod(c, 2, NULL, 0, NULL, NULL);
	return sent;
}

static int do_scan(io_connect_t c)
{
	if (g_join > 0 || g_worker_joining) return replay_cache(c);
	if (worker_up()) { int n = worker_scan_req(c); if (n >= 0) return n; }
	g_ncache = 0;
	int fd[2]; if (pipe(fd) != 0) return -errno;
	pid_t pid = fork();
	if (pid < 0) { close(fd[0]); close(fd[1]); return -errno; }
	if (pid == 0) { close(fd[0]); scan_child(fd[1]); }
	close(fd[1]);
	struct rtwl_bss_rec rec; int sent = 0; time_t t0 = time(NULL);
	for (;;) {
		size_t got = 0;
		while (got < sizeof(rec)) {
			ssize_t k = read(fd[0], (char *)&rec + got, sizeof(rec) - got);
			if (k <= 0) break;
			got += (size_t)k;
		}
		if (got != sizeof(rec)) break;
		if (IOConnectCallStructMethod(c, 1, &rec, sizeof(rec), NULL, NULL) == KERN_SUCCESS) sent++;
		/* scan-dump switch present: log each record as the kernel gets it (band labels, signal) */
		if (switch_on("scan-dump"))
			printf("rtw89d: rec %02x:%02x:%02x ch %u flags 0x%x rssi %d ssid_len %u\n", rec.bssid[3], rec.bssid[4], rec.bssid[5],
			    rec.channel, rec.chflags, rec.rssi, rec.ssid_len);
		if (g_ncache < 64) g_cache[g_ncache++] = rec;
		if (time(NULL) - t0 > 45) { stop_child(pid, 10); pid = 0; break; }
	}
	close(fd[0]);
	if (pid > 0) { int st = 0; waitpid(pid, &st, 0); }
	IOConnectCallScalarMethod(c, 2, NULL, 0, NULL, NULL);
	return sent;
}

/* RTW89Wifi attaches only once the bridge knows the radio's permanent address, and the bridge learns it the first
   time the chip is brought up. So when no front end is there yet but the bridge is, bring the chip up once (a scan
   whose results nobody takes) and give the front end a little time to appear. */
static io_service_t wait_for_front_end(void)
{
	io_service_t b = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("RTW89Bridge"));
	if (!b) return 0;
	CFTypeRef had = IORegistryEntryCreateCFProperty(b, CFSTR("rtwb-mac"), kCFAllocatorDefault, 0);
	IOObjectRelease(b);
	/* The address is already out and still nothing attached: the front end refused to start, and bringing the chip
	   up again would not change that. Say so and wait, so a restart loop does not cycle the radio every few seconds. */
	if (had) { CFRelease(had); fprintf(stderr, "rtw89d: the bridge has the radio's address but no front end attached; see rtww-state on the bridge\n"); sleep(300); return 0; }
	int fd[2]; if (pipe(fd) != 0) return 0;
	pid_t pid = fork();
	if (pid < 0) { close(fd[0]); close(fd[1]); return 0; }
	if (pid == 0) { close(fd[0]); scan_child(fd[1]); }
	close(fd[1]);
	char sink[512]; time_t t0 = time(NULL);
	while (read(fd[0], sink, sizeof(sink)) > 0)
		if (time(NULL) - t0 > 45) { stop_child(pid, 10); pid = 0; break; }
	close(fd[0]);
	if (pid > 0) waitpid(pid, NULL, 0);
	for (int i = 0; i < 100; i++) {
		io_service_t s = kernel_service();
		if (s) return s;
		usleep(100000);
	}
	return 0;
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	io_service_t s = kernel_service();
	if (!s) { printf("rtw89d: no front end yet; bringing the radio up once so the bridge learns its address\n"); s = wait_for_front_end(); }
	if (!s) { fprintf(stderr, "rtw89d: no RTW89Wifi, RTW89Legacy or RTW89Ether service\n"); return 2; }
	io_connect_t c = 0; kern_return_t kr = IOServiceOpen(s, mach_task_self(), 0, &c);
	IOObjectRelease(s);
	if (kr != KERN_SUCCESS) { fprintf(stderr, "rtw89d: IOServiceOpen 0x%x (root?)\n", kr); return 2; }
	printf("rtw89d: connected to %s\n", g_native ? "RTW89Wifi" : g_ether ? "RTW89Ether" : "RTW89Legacy");
	for (;;) {
		struct rtwl_cmd cmd; size_t sz = sizeof(cmd);
		memset(&cmd, 0, sizeof(cmd));
		kr = IOConnectCallStructMethod(c, 0, NULL, 0, &cmd, &sz);
		if (kr != KERN_SUCCESS) { fprintf(stderr, "rtw89d: GET_COMMAND 0x%x — exiting\n", kr); worker_end("daemon exiting"); return 1; }
		if (g_join > 0 && waitpid(g_join, NULL, WNOHANG) == g_join) { printf("rtw89d: join child exited\n"); g_join = 0; }
		worker_poll();
		if (g_worker > 0 && !g_worker_joining && time(NULL) - g_worker_used > RW_IDLE_S) worker_end("idle, the chip is powered down until the next request");
		if (cmd.cmd == RTWL_CMD_ASSOC || cmd.cmd == RTWL_CMD_DISASSOC) {
			struct rtwl_assoc a; size_t asz = sizeof(a); memset(&a, 0, sizeof(a));
			IOConnectCallStructMethod(c, 3, NULL, 0, &a, &asz);
			if (g_worker_joining) { worker_leave();
				time_t tn = time(NULL); struct tm tmv; localtime_r(&tn, &tmv);
				printf("rtw89d: previous resident link ended at %02d:%02d:%02d by cmd %u #%u\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, cmd.cmd, cmd.seq); }
			if (g_join > 0) { stop_child(g_join, 15); g_join = 0;
				time_t tn = time(NULL); struct tm tmv; localtime_r(&tn, &tmv);
				printf("rtw89d: previous link torn down at %02d:%02d:%02d by cmd %u #%u\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, cmd.cmd, cmd.seq); }
			if (cmd.cmd == RTWL_CMD_ASSOC) {
				if (worker_up() && worker_join_start(&a) == 0)
					printf("rtw89d: ASSOCIATE #%u -> resident worker %d\n", cmd.seq, (int)g_worker);
				else {
				pid_t pid = fork();
				if (pid == 0) join_child(&a);
				g_join = pid > 0 ? pid : 0; printf("rtw89d: ASSOCIATE #%u -> join child %d\n", cmd.seq, (int)g_join);
				}
				{ time_t tn = time(NULL); struct tm tmv; localtime_r(&tn, &tmv); const uint8_t *bb = a.raw + 0x30;
				  printf("rtw89d:   at %02d:%02d:%02d bssid %02x:%02x:%02x:%02x:%02x:%02x\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
				      bb[0], bb[1], bb[2], bb[3], bb[4], bb[5]); }
			}
			memset(&a, 0, sizeof(a));
		}
		if (cmd.cmd == RTWL_CMD_SCAN) {
			time_t t0 = time(NULL); int n = do_scan(c);
			printf("rtw89d: scan #%u -> %d BSS to the kernel in %ld s\n", cmd.seq, n, (long)(time(NULL) - t0));
		}
		usleep(100000);
	}
}
