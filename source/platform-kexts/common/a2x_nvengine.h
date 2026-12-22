/*
 * a2x_nvengine.h - variable store engine over an abstract EFI-style backend.
 * The kernel glue supplies ops that call the firmware runtime services; the
 * selftest supplies an in-memory backend that can inject faults.
 */
#ifndef A2X_NVENGINE_H
#define A2X_NVENGINE_H

#include "a2x_core.h"

#define A2X_VAR_MAX 4096          /* largest value the store accepts */

typedef struct a2x_nvops {
	/* name is UCS-2, NUL-terminated. size in/out in bytes. */
	uint64_t (*get)(void *c, const uint16_t *name, const a2x_guid *g,
	    uint32_t *attr, uint64_t *size, void *data);
	uint64_t (*set)(void *c, const uint16_t *name, const a2x_guid *g,
	    uint32_t attr, uint64_t size, const void *data);
	/* name buffer size in BYTES in/out */
	uint64_t (*next)(void *c, uint64_t *namebytes, uint16_t *name, a2x_guid *g);
	void *ctx;
} a2x_nvops;

typedef struct {
	a2x_nvops ops;
} a2x_nv;

/* Map status to an errno-flavoured int (0 ok). */
static inline int
a2x_nv_err(uint64_t st)
{
	switch (st) {
	case A2X_EFI_SUCCESS: return 0;
	case A2X_EFI_NOT_FOUND: return 2;              /* ENOENT */
	case A2X_EFI_INVALID_PARAMETER: return 22;     /* EINVAL */
	case A2X_EFI_BUFFER_TOO_SMALL: return 7;       /* E2BIG */
	case A2X_EFI_WRITE_PROTECTED: return 1;        /* EPERM */
	case A2X_EFI_SECURITY_VIOLATION: return 13;    /* EACCES */
	case A2X_EFI_OUT_OF_RESOURCES: return 28;      /* ENOSPC */
	case A2X_EFI_UNSUPPORTED: return 45;           /* ENOTSUP */
	default: return 5;                             /* EIO */
	}
}

/* Read: probes the size first, caps at A2X_VAR_MAX, retries once if the value
 * grew between the two calls. *len in: capacity of out; out: actual size. */
static inline int
a2x_nv_get(a2x_nv *nv, const char *key, const a2x_ctx *cx, void *out, size_t *len)
{
	a2x_guid g;
	const char *nm;
	uint16_t w[A2X_NAME_MAX + 2];
	uint64_t sz = 0, st = A2X_EFI_DEVICE_ERROR;
	uint32_t attr = 0;
	int tries;
	uint8_t tmp[A2X_VAR_MAX];
	if (a2x_var_parse(key, &g, &nm) < 0) { return 22; }
	if (a2x_utf8_to_ucs2(nm, w, sizeof(w) / 2) < 0) { return 22; }
	if (!a2x_policy_check(A2X_OP_READ, &g, nm, cx)) { return 1; }
	for (tries = 0; tries < 2; tries++) {
		sz = sizeof(tmp);
		st = nv->ops.get(nv->ops.ctx, w, &g, &attr, &sz, tmp);
		if (st == A2X_EFI_BUFFER_TOO_SMALL) {
			if (sz > A2X_VAR_MAX) { return 7; }   /* bigger than we accept */
			continue;
		}
		break;
	}
	if (st != A2X_EFI_SUCCESS) { return a2x_nv_err(st); }
	if (sz > *len) { *len = (size_t)sz; return 7; }
	memcpy(out, tmp, (size_t)sz);
	*len = (size_t)sz;
	return 0;
}

/* Write. Rejects over-size values, invalid types and boot-args > limit before
 * calling firmware. Zero-length data is a delete. */
static inline int
a2x_nv_set(a2x_nv *nv, const char *key, const a2x_ctx *cx, const void *data, size_t len)
{
	a2x_guid g;
	const char *nm;
	uint16_t w[A2X_NAME_MAX + 2];
	a2x_op op = len == 0 ? A2X_OP_DELETE : A2X_OP_WRITE;
	uint64_t st;
	if (a2x_var_parse(key, &g, &nm) < 0) { return 22; }
	if (a2x_utf8_to_ucs2(nm, w, sizeof(w) / 2) < 0) { return 22; }
	if (len > A2X_VAR_MAX) { return 7; }
	if (!a2x_policy_check(op, &g, nm, cx)) { return 1; }
	if (op == A2X_OP_WRITE && strcmp(nm, "boot-args") == 0 && len >= A2X_BOOT_LINE_MAX) {
		return 7;
	}
	if (op == A2X_OP_WRITE && a2x_type_of(nm) == A2X_T_BOOL && len > 0) {
		const char *s = (const char *)data;
		if (!(len == 4 && memcmp(s, "true", 4) == 0) && !(len == 5 && memcmp(s, "false", 5) == 0)
		    && !(len == 1 && (s[0] == 0 || s[0] == 1))) {
			return 22;
		}
	}
	st = nv->ops.set(nv->ops.ctx, w, &g, op == A2X_OP_DELETE ? 0 : A2X_VAR_DEFAULT,
	    len, data);
	/* deleting something that is not there is not an error */
	if (op == A2X_OP_DELETE && st == A2X_EFI_NOT_FOUND) { return 0; }
	return a2x_nv_err(st);
}

/* Enumerate readable variable keys; cb(ctx, key) per variable. Returns count
 * or negative errno. Names that fail UTF-8 conversion are skipped, not fatal.
 * Bounded at max_vars so a looping firmware cannot hang the caller. */
static inline int
a2x_nv_enum(a2x_nv *nv, const a2x_ctx *cx, int (*cb)(void *, const char *),
    void *cbctx, int max_vars)
{
	uint16_t w[A2X_NAME_MAX + 2];
	a2x_guid g;
	int n = 0, iter = 0;
	w[0] = 0;
	memset(&g, 0, sizeof(g));
	for (;;) {
		uint64_t nb = sizeof(w), st;
		char key[37 + A2X_NAME_MAX * 3 + 2], nm8[A2X_NAME_MAX * 3 + 2];
		size_t nc;
		if (iter++ > max_vars * 2) { return -5; }
		st = nv->ops.next(nv->ops.ctx, &nb, w, &g);
		if (st == A2X_EFI_NOT_FOUND) { break; }
		if (st != A2X_EFI_SUCCESS) { return -a2x_nv_err(st); }
		for (nc = 0; nc < nb / 2 && w[nc]; nc++) { }
		if (a2x_ucs2_to_utf8(w, nc, nm8, sizeof(nm8)) < 0) { continue; }
		if (a2x_var_key(&g, nm8, key, sizeof(key)) < 0) { continue; }
		if (!a2x_policy_check(A2X_OP_READ, &g, nm8, cx)) { continue; }
		if (n >= max_vars) { return -7; }
		if (cb && cb(cbctx, key)) { n++; break; }
		n++;
	}
	return n;
}

#endif
