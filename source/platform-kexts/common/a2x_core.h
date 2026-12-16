/*
 * a2x_core.h - decision logic shared by the three firmware drivers and their
 * userspace selftests. Pure C, no allocation, every read bounds-checked.
 *
 * Specs used: UEFI 2.10 (4.2 table header CRC, 8.2 variable services, 2.3.4
 * x64 ABI), DMTF DSP0134 SMBIOS 3.x (5.2 entry points, 6.1 structure format),
 * and the public behaviour of the kernel's NVRAM class in apple-oss-distributions
 * xnu (variable naming "GUID:name", permission classes). Nothing here is copied
 * from any Apple binary.
 */
#ifndef A2X_CORE_H
#define A2X_CORE_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "a2x_efi.h"

/* ------------------------------------------------------------------ crc32 */
static inline uint32_t
a2x_crc32_update(uint32_t crc, const void *buf, size_t len)
{
	const uint8_t *p = (const uint8_t *)buf;
	size_t i;
	int b;
	crc = ~crc;
	for (i = 0; i < len; i++) {
		crc ^= p[i];
		for (b = 0; b < 8; b++) {
			crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1));
		}
	}
	return ~crc;
}

/*
 * Validate an EFI table header in place. 0 = ok; -1 null; -2 signature;
 * -3 header_size out of range; -4 CRC32 mismatch. The CRC field is treated as
 * zero without writing to the (firmware-owned) table.
 */
static inline int
a2x_efi_table_check(const void *tbl, uint64_t sig, uint32_t min_size)
{
	const uint8_t *p = (const uint8_t *)tbl;
	a2x_efi_hdr h;
	uint32_t crc, zero = 0;
	if (!tbl) {
		return -1;
	}
	memcpy(&h, p, sizeof(h));
	if (h.signature != sig) {
		return -2;
	}
	if (h.header_size < min_size || h.header_size > 4096) {
		return -3;
	}
	crc = a2x_crc32_update(0, p, 16);                 /* sig, rev, hdr_size */
	crc = a2x_crc32_update(crc, &zero, 4);            /* crc field as zero  */
	crc = a2x_crc32_update(crc, p + 20, h.header_size - 20);
	return crc == h.crc32 ? 0 : -4;
}

/* ------------------------------------------------------------------- guid */
static const a2x_guid A2X_GUID_APPLE_NVRAM = { 0x7C436110, 0xAB2A, 0x4BBB,
	{ 0xA8, 0x80, 0xFE, 0x41, 0x99, 0x5C, 0x9F, 0x82 } };
static const a2x_guid A2X_GUID_APPLE_SYSTEM = { 0x40A0DDD2, 0x77F8, 0x4392,
	{ 0xB4, 0xA3, 0x1E, 0x73, 0x04, 0x20, 0x65, 0x16 } };
static const a2x_guid A2X_GUID_APPLE_WIFI = { 0x36C28AB5, 0x6566, 0x4C50,
	{ 0x9E, 0xBD, 0xCB, 0xB9, 0x20, 0xF8, 0x38, 0x43 } };
/* OpenCore (UpdateSMBIOSMode = Custom) installs the Mac SMBIOS under these GUIDs, one digit off the standard ones,
 * and leaves the PC firmware's own table under the standard GUIDs. The Mac table is the one the OS must see. */
static const a2x_guid A2X_GUID_OC_SMBIOS = { 0xEB9D2D35, 0x2D88, 0x11D3,
	{ 0x9A, 0x16, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D } };
static const a2x_guid A2X_GUID_OC_SMBIOS3 = { 0xF2FD1545, 0x9794, 0x4A2C,
	{ 0x99, 0x2E, 0xE5, 0xBB, 0xCF, 0x20, 0xE3, 0x94 } };
static const a2x_guid A2X_GUID_SMBIOS = { 0xEB9D2D31, 0x2D88, 0x11D3,
	{ 0x9A, 0x16, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D } };
static const a2x_guid A2X_GUID_SMBIOS3 = { 0xF2FD1544, 0x9794, 0x4A2C,
	{ 0x99, 0x2E, 0xE5, 0xBB, 0xCF, 0x20, 0xE3, 0x94 } };

static inline int
a2x_guid_eq(const a2x_guid *a, const a2x_guid *b)
{
	return memcmp(a, b, sizeof(*a)) == 0;
}

static inline int
a2x_hexv(char c)
{
	if (c >= '0' && c <= '9') { return c - '0'; }
	if (c >= 'a' && c <= 'f') { return c - 'a' + 10; }
	if (c >= 'A' && c <= 'F') { return c - 'A' + 10; }
	return -1;
}

/* "8-4-4-4-12" hex text -> guid. 0 ok, -1 malformed. s must have >= 36 chars. */
static inline int
a2x_guid_parse(const char *s, a2x_guid *g)
{
	static const int dash[4] = { 8, 13, 18, 23 };
	uint8_t raw[16];
	int i, k = 0, hi = -1;
	for (i = 0; i < 36; i++) {
		int v;
		if (i == dash[0] || i == dash[1] || i == dash[2] || i == dash[3]) {
			if (s[i] != '-') { return -1; }
			continue;
		}
		v = a2x_hexv(s[i]);
		if (v < 0) { return -1; }
		if (hi < 0) { hi = v; } else { raw[k++] = (uint8_t)((hi << 4) | v); hi = -1; }
	}
	g->d1 = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16) | ((uint32_t)raw[2] << 8) | raw[3];
	g->d2 = (uint16_t)((raw[4] << 8) | raw[5]);
	g->d3 = (uint16_t)((raw[6] << 8) | raw[7]);
	memcpy(g->d4, raw + 8, 8);
	return 0;
}

static inline void
a2x_guid_format(const a2x_guid *g, char out[37])
{
	static const char hx[] = "0123456789ABCDEF";
	uint8_t raw[16];
	int i, k = 0;
	raw[0] = (uint8_t)(g->d1 >> 24); raw[1] = (uint8_t)(g->d1 >> 16);
	raw[2] = (uint8_t)(g->d1 >> 8);  raw[3] = (uint8_t)g->d1;
	raw[4] = (uint8_t)(g->d2 >> 8);  raw[5] = (uint8_t)g->d2;
	raw[6] = (uint8_t)(g->d3 >> 8);  raw[7] = (uint8_t)g->d3;
	memcpy(raw + 8, g->d4, 8);
	for (i = 0; i < 16; i++) {
		if (i == 4 || i == 6 || i == 8 || i == 10) { out[k++] = '-'; }
		out[k++] = hx[raw[i] >> 4];
		out[k++] = hx[raw[i] & 15];
	}
	out[k] = 0;
}

/* -------------------------------------------------------------- utf8/ucs2 */
/* UTF-8 -> UCS-2 (BMP only). Returns char count excl. NUL, or -1 if invalid
 * (overlong, surrogate, >U+FFFF, truncated) or it does not fit in cap. */
static inline int
a2x_utf8_to_ucs2(const char *s, uint16_t *out, size_t cap)
{
	const uint8_t *p = (const uint8_t *)s;
	size_t n = 0;
	while (*p) {
		uint32_t c;
		if (p[0] < 0x80) { c = p[0]; p += 1; }
		else if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
			c = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
			if (c < 0x80) { return -1; }
			p += 2;
		} else if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
			c = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
			if (c < 0x800 || (c >= 0xD800 && c <= 0xDFFF)) { return -1; }
			p += 3;
		} else { return -1; }
		if (n + 1 >= cap) { return -1; }
		out[n++] = (uint16_t)c;
	}
	if (n + 1 > cap) { return -1; }
	out[n] = 0;
	return (int)n;
}

/* UCS-2 (nchars, no NUL needed) -> UTF-8. Returns bytes excl. NUL or -1. */
static inline int
a2x_ucs2_to_utf8(const uint16_t *in, size_t nchars, char *out, size_t cap)
{
	size_t i, n = 0;
	for (i = 0; i < nchars; i++) {
		uint32_t c = in[i];
		if (c >= 0xD800 && c <= 0xDFFF) { return -1; }
		if (c < 0x80) {
			if (n + 2 > cap) { return -1; }
			out[n++] = (char)c;
		} else if (c < 0x800) {
			if (n + 3 > cap) { return -1; }
			out[n++] = (char)(0xC0 | (c >> 6)); out[n++] = (char)(0x80 | (c & 0x3F));
		} else {
			if (n + 4 > cap) { return -1; }
			out[n++] = (char)(0xE0 | (c >> 12)); out[n++] = (char)(0x80 | ((c >> 6) & 0x3F));
			out[n++] = (char)(0x80 | (c & 0x3F));
		}
	}
	if (n + 1 > cap) { return -1; }
	out[n] = 0;
	return (int)n;
}

/* ------------------------------------------------------- variable naming */
#define A2X_NAME_MAX 255                 /* characters, exclusive of NUL */

/* "GUID:name" -> (guid, name pointer into key). A key that does not start with
 * a well-formed GUID and ':' is a bare name in the Apple NVRAM namespace.
 * Returns 1 if a GUID prefix was present, 0 if bare, -1 if name is empty or
 * longer than A2X_NAME_MAX. */
static inline int
a2x_var_parse(const char *key, a2x_guid *g, const char **name)
{
	size_t len = strlen(key);
	int had = 0;
	a2x_guid t;
	const char *nm = key;
	if (len >= 37 && key[36] == ':' && a2x_guid_parse(key, &t) == 0) {
		*g = t; nm = key + 37; had = 1;
	} else {
		*g = A2X_GUID_APPLE_NVRAM;
	}
	if (*nm == 0 || strlen(nm) > A2X_NAME_MAX) {
		return -1;
	}
	*name = nm;
	return had;
}

/* Inverse: bare name in the Apple namespace, else "GUID:name". */
static inline int
a2x_var_key(const a2x_guid *g, const char *name, char *out, size_t cap)
{
	size_t nl = strlen(name);
	if (a2x_guid_eq(g, &A2X_GUID_APPLE_NVRAM)) {
		if (nl + 1 > cap) { return -1; }
		memcpy(out, name, nl + 1);
		return (int)nl;
	}
	if (37 + nl + 1 > cap) { return -1; }
	a2x_guid_format(g, out);
	out[36] = ':';
	memcpy(out + 37, name, nl + 1);
	return (int)(37 + nl);
}

/* ------------------------------------------------------ variable policy */
typedef enum { A2X_OP_READ = 0, A2X_OP_WRITE = 1, A2X_OP_DELETE = 2 } a2x_op;
typedef enum { A2X_T_DATA = 0, A2X_T_STRING, A2X_T_BOOL, A2X_T_NUMBER } a2x_vtype;

/* decision context, filled by the kernel side (or by a selftest) */
typedef struct {
	int kernel;            /* caller is kernel_task */
	int admin;             /* caller holds the administrator privilege */
	int read_ent;          /* general NVRAM read entitlement */
	int write_ent;         /* general NVRAM write entitlement */
	int restore_boot;      /* running a restore */
	int internal_build;    /* Apple-internal SIP bit */
	int nvram_restricted;  /* SIP does not allow unrestricted NVRAM */
	int (*has_ent)(void *, const char *);   /* variable-specific entitlements */
	void *ent_ctx;
} a2x_ctx;

enum { P_ROOT = 1, P_USERW = 2, P_KERNEL = 4, P_RESETDEL = 8, P_NODEL = 16,
       P_HIDDEN = 32, P_INTERNAL = 64, P_RESTORE = 128, P_SIP = 256 };

typedef struct { const char *name; unsigned flags; } a2x_perm_ent;
static const a2x_perm_ent a2x_perms[] = {
	{ "aapl,pci", P_ROOT },
	{ "battery-health", P_ROOT | P_NODEL },
	{ "boot-image", P_USERW },
	{ "com.apple.System.fp-state", P_KERNEL },
	{ "enable-ephdm", P_RESTORE },
	{ "fm-account-masked", P_ROOT | P_NODEL },
	{ "fm-activation-locked", P_ROOT | P_NODEL },
	{ "fm-spkeys", P_ROOT | P_NODEL },
	{ "fm-spstatus", P_ROOT | P_NODEL },
	{ "policy-nonce-digests", P_RESETDEL },
	{ "recoveryos-passcode-blob", P_HIDDEN },
	{ "security-password", P_ROOT },
	{ "system-passcode-lock-blob", P_HIDDEN },
	{ "reclaim-int", P_INTERNAL },
	{ "csr-active-config", P_SIP },
	{ NULL, 0 }
};

typedef struct { unsigned ops; int guids; const char *name; const char *ent; } a2x_ent_ent;
#define EG_APPLE 1
#define EG_SYS   2
#define EG_WIFI  4
#define OPM(o) (1u << (o))
static const a2x_ent_ent a2x_ents[] = {
	{ OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE, "ownership-warning", "com.apple.private.iokit.ddl-write" },
	{ OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE | EG_SYS, "BluetoothInfo", "com.apple.private.iokit.nvram-bluetooth" },
	{ OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE | EG_SYS, "BluetoothUHEDevices", "com.apple.private.iokit.nvram-bluetooth" },
	{ OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE, "bluetoothExternalDongleFailed", "com.apple.private.iokit.nvram-bluetooth" },
	{ OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE, "bluetoothInternalControllerInfo", "com.apple.private.iokit.nvram-bluetooth" },
	{ OPM(A2X_OP_READ), EG_SYS | EG_WIFI, "current-network", "com.apple.private.security.nvram.wifi-psks" },
	{ OPM(A2X_OP_READ), EG_SYS | EG_WIFI, "preferred-networks", "com.apple.private.security.nvram.wifi-psks" },
	{ OPM(A2X_OP_READ), EG_SYS | EG_WIFI, "preferred-count", "com.apple.private.security.nvram.wifi-psks" },
	{ OPM(A2X_OP_READ) | OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE | EG_SYS, "fmm-mobileme-token-FMM", "com.apple.private.security.nvram.fmm" },
	{ OPM(A2X_OP_READ) | OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE | EG_SYS, "fmm-mobileme-token-FMM-BridgeHasAccount", "com.apple.private.security.nvram.fmm" },
	{ OPM(A2X_OP_READ) | OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE | EG_SYS, "fmm-computer-name", "com.apple.private.security.nvram.fmm" },
	{ OPM(A2X_OP_WRITE) | OPM(A2X_OP_DELETE), EG_APPLE | EG_SYS, "rdma-enable", "com.apple.private.iokit.rdma" },
	{ 0, 0, NULL, NULL }
};

static inline unsigned
a2x_perm_of(const char *name)
{
	const a2x_perm_ent *e;
	for (e = a2x_perms; e->name; e++) {
		if (strcmp(e->name, name) == 0) { return e->flags; }
	}
	return 0;
}

/* 1 = allowed, 0 = denied */
static inline int
a2x_policy_check(a2x_op op, const a2x_guid *g, const char *name, const a2x_ctx *c)
{
	unsigned perm = a2x_perm_of(name);
	int gmask = a2x_guid_eq(g, &A2X_GUID_APPLE_NVRAM) ? EG_APPLE :
	            a2x_guid_eq(g, &A2X_GUID_APPLE_SYSTEM) ? EG_SYS :
	            a2x_guid_eq(g, &A2X_GUID_APPLE_WIFI) ? EG_WIFI : 0;
	int var_ent = 0;
	const a2x_ent_ent *e;

	/* variable-specific entitlement: when a rule applies and the caller lacks
	 * it, the answer is no, whatever else the caller holds (kernel excepted) */
	for (e = a2x_ents; e->name; e++) {
		if ((e->ops & OPM(op)) && (e->guids & gmask) && strcmp(e->name, name) == 0) {
			if (!c->kernel) {
				var_ent = c->has_ent ? c->has_ent(c->ent_ctx, e->ent) : 0;
				if (!var_ent) { return 0; }
			}
			break;
		}
	}
	if ((perm & P_KERNEL) || strncmp(name, "krn.", 4) == 0) {
		return c->kernel;
	}
	if ((perm & P_RESTORE) && op != A2X_OP_READ) {
		return c->restore_boot;
	}
	if ((perm & P_INTERNAL) && !c->internal_build) {
		return 0;
	}
	if ((perm & P_SIP) && op != A2X_OP_READ && !c->kernel && c->nvram_restricted) {
		return 0;
	}
	switch (op) {
	case A2X_OP_READ:
		if (perm & P_HIDDEN) { return c->kernel; }
		/* default class is full access for readers */
		if (!(perm & (P_ROOT | P_NODEL | P_RESETDEL)) || c->kernel || c->admin || c->read_ent || var_ent) {
			return 1;
		}
		return 0;
	case A2X_OP_DELETE:
		if (perm & (P_NODEL | P_RESETDEL)) { return 0; }
		/* fallthrough */
	case A2X_OP_WRITE:
	default:
		return c->kernel || (perm & P_USERW) || c->admin || c->write_ent || var_ent;
	}
}

/* ------------------------------------------------------- variable types */
typedef struct { const char *name; a2x_vtype t; } a2x_type_ent;
static const a2x_type_ent a2x_types[] = {
	{ "auto-boot?", A2X_T_BOOL }, { "boot-args", A2X_T_STRING },
	{ "boot-command", A2X_T_STRING }, { "boot-device", A2X_T_STRING },
	{ "boot-file", A2X_T_STRING }, { "boot-screen", A2X_T_STRING },
	{ "boot-script", A2X_T_STRING }, { "console-screen", A2X_T_STRING },
	{ "default-client-ip", A2X_T_STRING }, { "default-gateway-ip", A2X_T_STRING },
	{ "default-mac-address?", A2X_T_BOOL }, { "default-router-ip", A2X_T_STRING },
	{ "default-server-ip", A2X_T_STRING }, { "default-subnet-mask", A2X_T_STRING },
	{ "diag-device", A2X_T_STRING }, { "diag-file", A2X_T_STRING },
	{ "diag-switch?", A2X_T_BOOL }, { "fcode-debug?", A2X_T_BOOL },
	{ "input-device", A2X_T_STRING }, { "input-device-1", A2X_T_STRING },
	{ "little-endian?", A2X_T_BOOL }, { "mouse-device", A2X_T_STRING },
	{ "nvramrc", A2X_T_STRING }, { "oem-banner", A2X_T_STRING },
	{ "oem-banner?", A2X_T_BOOL }, { "oem-logo", A2X_T_STRING },
	{ "oem-logo?", A2X_T_BOOL }, { "output-device", A2X_T_STRING },
	{ "output-device-1", A2X_T_STRING }, { "real-mode?", A2X_T_BOOL },
	{ "security-mode", A2X_T_STRING }, { "use-generic?", A2X_T_BOOL },
	{ "use-nvramrc?", A2X_T_BOOL },
	{ NULL, A2X_T_DATA }
};

static inline a2x_vtype
a2x_type_of(const char *name)
{
	const a2x_type_ent *e;
	for (e = a2x_types; e->name; e++) {
		if (strcmp(e->name, name) == 0) { return e->t; }
	}
	return A2X_T_DATA;
}

#define A2X_BOOT_LINE_MAX 1024           /* boot-args size limit */

/* ------------------------------------------------------------- SMBIOS */
#define A2X_SM_MAX_TABLE  (1u << 20)     /* sanity cap on a structure table */

enum {
	A2X_SM_OK = 0, A2X_SM_E_NULL = -1, A2X_SM_E_SHORT = -2, A2X_SM_E_ANCHOR = -3,
	A2X_SM_E_CSUM = -4, A2X_SM_E_LEN = -5, A2X_SM_E_TRUNC = -6, A2X_SM_E_BADHDR = -7,
	A2X_SM_E_CAP = -8
};

typedef struct {
	int       is3;                /* 3.x 64-bit entry point */
	uint8_t   major, minor;
	uint64_t  table_addr;
	uint32_t  table_len;          /* exact (2.x) or maximum (3.x) */
	uint16_t  count;              /* 2.x structure count; 0 for 3.x */
} a2x_sm_eps;

static inline int
a2x_sum8(const uint8_t *p, size_t n)
{
	unsigned s = 0;
	size_t i;
	for (i = 0; i < n; i++) { s += p[i]; }
	return (int)(s & 0xFF);
}

/* Validate and decode an entry point from `len` readable bytes at p. */
static inline int
a2x_sm_eps_parse(const uint8_t *p, size_t len, a2x_sm_eps *out)
{
	if (!p || !out) { return A2X_SM_E_NULL; }
	memset(out, 0, sizeof(*out));
	if (len >= 5 && memcmp(p, "_SM3_", 5) == 0) {
		uint32_t maxsz;
		uint64_t addr;
		if (len < 24) { return A2X_SM_E_SHORT; }
		if (p[6] != 24 || p[6] > len) { return A2X_SM_E_LEN; }
		if (a2x_sum8(p, p[6]) != 0) { return A2X_SM_E_CSUM; }
		memcpy(&maxsz, p + 12, 4);
		memcpy(&addr, p + 16, 8);
		out->is3 = 1; out->major = p[7]; out->minor = p[8];
		out->table_addr = addr; out->table_len = maxsz;
	} else if (len >= 4 && memcmp(p, "_SM_", 4) == 0) {
		uint16_t tl, cnt;
		uint32_t addr;
		if (len < 31) { return A2X_SM_E_SHORT; }
		if (p[5] < 31 || p[5] > len) { return A2X_SM_E_LEN; }
		if (a2x_sum8(p, p[5]) != 0) { return A2X_SM_E_CSUM; }
		if (memcmp(p + 16, "_DMI_", 5) != 0) { return A2X_SM_E_ANCHOR; }
		if (a2x_sum8(p + 16, 15) != 0) { return A2X_SM_E_CSUM; }
		memcpy(&tl, p + 22, 2); memcpy(&addr, p + 24, 4); memcpy(&cnt, p + 28, 2);
		out->major = p[6]; out->minor = p[7];
		out->table_addr = addr; out->table_len = tl; out->count = cnt;
	} else {
		return A2X_SM_E_ANCHOR;
	}
	if (out->table_len == 0 || out->table_addr == 0) { return A2X_SM_E_LEN; }
	if (out->table_len > A2X_SM_MAX_TABLE) { return A2X_SM_E_CAP; }
	return A2X_SM_OK;
}

/* Walk structures. cb returns nonzero to stop. Returns number of structures
 * visited, or a negative A2X_SM_E_* if the table is damaged (the structures
 * seen before the damage have still been passed to cb). */
typedef int (*a2x_sm_cb)(void *ctx, uint8_t type, uint8_t len, uint16_t handle,
    const uint8_t *s, const uint8_t *strs, const uint8_t *limit);

static inline int
a2x_sm_walk(const uint8_t *tbl, size_t len, a2x_sm_cb cb, void *ctx)
{
	const uint8_t *p = tbl, *limit = tbl + len;
	int n = 0;
	if (!tbl) { return A2X_SM_E_NULL; }
	while (p < limit) {
		uint8_t type, slen;
		uint16_t handle;
		const uint8_t *strs, *q;
		if ((size_t)(limit - p) < 4) { return A2X_SM_E_TRUNC; }
		type = p[0]; slen = p[1]; memcpy(&handle, p + 2, 2);
		if (slen < 4) { return A2X_SM_E_BADHDR; }
		if ((size_t)(limit - p) < slen) { return A2X_SM_E_TRUNC; }
		strs = p + slen;
		q = strs;
		/* string set ends at the first two consecutive NULs */
		if (q + 1 < limit && q[0] == 0 && q[1] == 0) {
			q += 2;
		} else {
			for (;;) {
				if (q + 1 >= limit) { return A2X_SM_E_TRUNC; }
				if (q[0] == 0 && q[1] == 0) { q += 2; break; }
				q++;
			}
		}
		n++;
		if (cb && cb(ctx, type, slen, handle, p, strs, limit)) { return n; }
		if (type == 127) { return n; }
		p = q;
	}
	return n;
}

/* 1-based string index into the string set after the formatted area; "" for
 * idx 0 or out of range. Always NUL-terminated within `cap`. */
static inline void
a2x_sm_string(const uint8_t *strs, const uint8_t *limit, unsigned idx, char *out, size_t cap)
{
	const uint8_t *q = strs;
	unsigned i = 1;
	size_t k = 0;
	if (!cap) { return; }
	out[0] = 0;
	if (idx == 0) { return; }
	while (q < limit && *q) {
		const uint8_t *e = q;
		while (e < limit && *e) { e++; }
		if (e >= limit) { return; }           /* unterminated */
		if (i == idx) {
			while (q < e && k + 1 < cap) { out[k++] = (char)*q++; }
			out[k] = 0;
			return;
		}
		q = e + 1; i++;
	}
}

typedef struct {
	int  have1, have2, have0;
	char sys_mfr[64], sys_product[64], sys_version[64], sys_serial[64];
	char brd_mfr[64], brd_product[64], brd_version[64], brd_serial[64];
	char bios_vendor[64], bios_version[64];
	uint8_t uuid[16];
	int  have_uuid;
	int  nstruct;
} a2x_sm_info;

static inline int
a2x_sm_info_cb(void *ctx, uint8_t type, uint8_t len, uint16_t handle,
    const uint8_t *s, const uint8_t *strs, const uint8_t *limit)
{
	a2x_sm_info *i = (a2x_sm_info *)ctx;
	(void)handle;
	i->nstruct++;
	if (type == 0 && len >= 9 && !i->have0) {
		a2x_sm_string(strs, limit, s[4], i->bios_vendor, sizeof(i->bios_vendor));
		a2x_sm_string(strs, limit, s[5], i->bios_version, sizeof(i->bios_version));
		i->have0 = 1;
	} else if (type == 1 && len >= 8 && !i->have1) {
		a2x_sm_string(strs, limit, s[4], i->sys_mfr, sizeof(i->sys_mfr));
		a2x_sm_string(strs, limit, s[5], i->sys_product, sizeof(i->sys_product));
		a2x_sm_string(strs, limit, s[6], i->sys_version, sizeof(i->sys_version));
		a2x_sm_string(strs, limit, s[7], i->sys_serial, sizeof(i->sys_serial));
		if (len >= 0x18) { memcpy(i->uuid, s + 8, 16); i->have_uuid = 1; }
		i->have1 = 1;
	} else if (type == 2 && len >= 8 && !i->have2) {
		a2x_sm_string(strs, limit, s[4], i->brd_mfr, sizeof(i->brd_mfr));
		a2x_sm_string(strs, limit, s[5], i->brd_product, sizeof(i->brd_product));
		a2x_sm_string(strs, limit, s[6], i->brd_version, sizeof(i->brd_version));
		a2x_sm_string(strs, limit, s[7], i->brd_serial, sizeof(i->brd_serial));
		i->have2 = 1;
	}
	return 0;
}

static inline int
a2x_sm_summarize(const uint8_t *tbl, size_t len, a2x_sm_info *info)
{
	memset(info, 0, sizeof(*info));
	return a2x_sm_walk(tbl, len, a2x_sm_info_cb, info);
}

#endif /* A2X_CORE_H */
