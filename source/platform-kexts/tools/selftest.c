/* Userspace selftest for the shared firmware-driver logic.
 * Build: cc -O2 -DSELFTEST -I../common selftest.c -o selftest */
#include <stdio.h>
#include <stdlib.h>
#include "a2x_nvengine.h"

static int fails, arms;
#define ARM(name, cond, ...) do { arms++; if (cond) { printf("ok   %s\n", name); } \
	else { fails++; printf("FAIL %s  (", name); printf(__VA_ARGS__); printf(")\n"); } } while (0)

/* ---- fake firmware store ---- */
#define MAXV 16
static struct { uint16_t name[64]; a2x_guid g; uint32_t attr; uint8_t d[A2X_VAR_MAX + 64]; uint64_t n; int used; } store[MAXV];
static int fault_full;

static int wl(const uint16_t *a) { int n = 0; while (a[n]) n++; return n; }
static int weq(const uint16_t *a, const uint16_t *b) { return wl(a) == wl(b) && !memcmp(a, b, wl(a) * 2); }

static uint64_t f_get(void *c, const uint16_t *nm, const a2x_guid *g, uint32_t *at, uint64_t *sz, void *d)
{
	int i; (void)c;
	for (i = 0; i < MAXV; i++) if (store[i].used && weq(store[i].name, nm) && a2x_guid_eq(&store[i].g, g)) {
		if (*sz < store[i].n) { *sz = store[i].n; return A2X_EFI_BUFFER_TOO_SMALL; }
		memcpy(d, store[i].d, store[i].n); *sz = store[i].n; *at = store[i].attr; return 0;
	}
	return A2X_EFI_NOT_FOUND;
}
static uint64_t f_set(void *c, const uint16_t *nm, const a2x_guid *g, uint32_t at, uint64_t sz, const void *d)
{
	int i, fr = -1; (void)c;
	for (i = 0; i < MAXV; i++) {
		if (store[i].used && weq(store[i].name, nm) && a2x_guid_eq(&store[i].g, g)) {
			if (sz == 0) { store[i].used = 0; return 0; }
			memcpy(store[i].d, d, sz); store[i].n = sz; return 0;
		}
		if (!store[i].used && fr < 0) fr = i;
	}
	if (sz == 0) return A2X_EFI_NOT_FOUND;
	if (fault_full || fr < 0) return A2X_EFI_OUT_OF_RESOURCES;
	memcpy(store[fr].name, nm, (wl(nm) + 1) * 2); store[fr].g = *g; store[fr].attr = at;
	memcpy(store[fr].d, d, sz); store[fr].n = sz; store[fr].used = 1; return 0;
}
static int cursor;
static uint64_t f_next(void *c, uint64_t *nb, uint16_t *nm, a2x_guid *g)
{
	int i; (void)c; (void)g;
	if (nm[0] == 0) cursor = -1;
	for (i = cursor + 1; i < MAXV; i++) if (store[i].used) {
		if (*nb < (uint64_t)(wl(store[i].name) + 1) * 2) { *nb = (wl(store[i].name) + 1) * 2; return A2X_EFI_BUFFER_TOO_SMALL; }
		memcpy(nm, store[i].name, (wl(store[i].name) + 1) * 2); *nb = (wl(nm) + 1) * 2; *g = store[i].g; cursor = i; return 0;
	}
	return A2X_EFI_NOT_FOUND;
}

static int ent_has(void *c, const char *e) { return c && !strcmp((const char *)c, e); }
static int count_cb(void *c, const char *k) { (void)k; (*(int *)c)++; return 0; }

static void test_crc_and_hdr(void)
{
	uint8_t t[136];
	a2x_efi_hdr h;
	uint32_t z = 0, crc;
	ARM("crc32 of '123456789' is CBF43926", a2x_crc32_update(0, "123456789", 9) == 0xCBF43926u, "got %08x", a2x_crc32_update(0, "123456789", 9));
	memset(t, 0x5A, sizeof(t));
	memset(&h, 0, sizeof(h)); h.signature = A2X_EFI_RUNTIME_SIG; h.revision = 0x20000; h.header_size = sizeof(t);
	memcpy(t, &h, sizeof(h));
	crc = a2x_crc32_update(0, t, 16); crc = a2x_crc32_update(crc, &z, 4); crc = a2x_crc32_update(crc, t + 20, sizeof(t) - 20);
	memcpy(t + 16, &crc, 4);
	ARM("good EFI runtime header validates", a2x_efi_table_check(t, A2X_EFI_RUNTIME_SIG, A2X_RT_MIN_SIZE) == 0, "rc");
	t[100] ^= 1;
	ARM("FAILURE: flipped body bit -> CRC mismatch (-4)", a2x_efi_table_check(t, A2X_EFI_RUNTIME_SIG, A2X_RT_MIN_SIZE) == -4, "rc");
	t[100] ^= 1;
	ARM("FAILURE: wrong signature -> -2", a2x_efi_table_check(t, A2X_EFI_SYSTEM_TABLE_SIG, 24) == -2, "rc");
	ARM("FAILURE: NULL table -> -1", a2x_efi_table_check(NULL, A2X_EFI_RUNTIME_SIG, 24) == -1, "rc");
	h.header_size = 8; memcpy(t, &h, sizeof(h));
	ARM("FAILURE: header_size below minimum -> -3", a2x_efi_table_check(t, A2X_EFI_RUNTIME_SIG, A2X_RT_MIN_SIZE) == -3, "rc");
}

static void test_frame(void)
{
	a2x_efi_frame f;
	uint64_t a[6] = { 11, 22, 33, 44, 55, 66 };
	ARM("FAILURE: argc over max rejected", a2x_efi_frame_build(&f, a, 9) == -1, "rc");
	a2x_efi_frame_build(&f, a, 6);
	ARM("MS x64 frame: args 1-4 in rcx/rdx/r8/r9", f.rcx == 11 && f.rdx == 22 && f.r8 == 33 && f.r9 == 44, "%llu %llu %llu %llu", (unsigned long long)f.rcx, (unsigned long long)f.rdx, (unsigned long long)f.r8, (unsigned long long)f.r9);
	ARM("MS x64 frame: arg5/6 above 32-byte shadow", f.stack[4] == 55 && f.stack[5] == 66, "%llu %llu", (unsigned long long)f.stack[4], (unsigned long long)f.stack[5]);
	ARM("MS x64 frame: stack size 16-multiple, >= 6*8", f.stack_size % 16 == 0 && f.stack_size >= 48, "%zu", f.stack_size);
}

static void test_names(void)
{
	a2x_guid g; const char *n; char key[300]; uint16_t w[8];
	ARM("bare name -> Apple namespace", a2x_var_parse("boot-args", &g, &n) == 0 && a2x_guid_eq(&g, &A2X_GUID_APPLE_NVRAM) && !strcmp(n, "boot-args"), "rc");
	ARM("GUID:name parsed", a2x_var_parse("36C28AB5-6566-4C50-9EBD-CBB920F83843:current-network", &g, &n) == 1 && a2x_guid_eq(&g, &A2X_GUID_APPLE_WIFI) && !strcmp(n, "current-network"), "rc");
	ARM("FAILURE: unknown/garbled GUID prefix is treated as a bare name, not a crash", a2x_var_parse("ZZZZZZZZ-6566-4C50-9EBD-CBB920F83843:x", &g, &n) == 0, "rc");
	ARM("FAILURE: empty name rejected", a2x_var_parse("", &g, &n) == -1 && a2x_var_parse("36C28AB5-6566-4C50-9EBD-CBB920F83843:", &g, &n) == -1, "rc");
	a2x_var_key(&A2X_GUID_APPLE_WIFI, "x", key, sizeof(key));
	ARM("key round trip keeps non-Apple GUID prefix", !strcmp(key, "36C28AB5-6566-4C50-9EBD-CBB920F83843:x"), "%s", key);
	ARM("FAILURE: UTF-8 overlong rejected", a2x_utf8_to_ucs2("\xC0\x80", w, 8) == -1, "rc");
	ARM("FAILURE: UTF-8 beyond BMP rejected", a2x_utf8_to_ucs2("\xF0\x9F\x98\x80", w, 8) == -1, "rc");
	ARM("FAILURE: name over capacity rejected", a2x_utf8_to_ucs2("abcdefghij", w, 8) == -1, "rc");
}

static void test_nv(void)
{
	a2x_nv nv = { { f_get, f_set, f_next, NULL } };
	a2x_ctx root = { 0 }, kern = { 0 }, user = { 0 }, ent = { 0 };
	uint8_t buf[A2X_VAR_MAX + 8], big[A2X_VAR_MAX + 8];
	size_t len; int rc, n = 0;
	root.admin = 1; kern.kernel = 1; user.nvram_restricted = 1;
	ent.has_ent = ent_has; ent.ent_ctx = "com.apple.private.iokit.nvram-bluetooth";

	len = sizeof(buf);
	ARM("round trip: write then read back", a2x_nv_set(&nv, "boot-args", &root, "-v", 2) == 0 && a2x_nv_get(&nv, "boot-args", &root, buf, &len) == 0 && len == 2 && !memcmp(buf, "-v", 2), "len %zu", len);
	len = sizeof(buf);
	ARM("FAILURE: missing variable -> ENOENT", a2x_nv_get(&nv, "nope", &root, buf, &len) == 2, "rc");
	memset(big, 'a', sizeof(big));
	ARM("FAILURE: value over size cap -> E2BIG, store untouched", a2x_nv_set(&nv, "big", &root, big, A2X_VAR_MAX + 1) == 7, "rc");
	len = sizeof(buf);
	ARM("  ...and nothing was stored", a2x_nv_get(&nv, "big", &root, buf, &len) == 2, "rc");
	ARM("FAILURE: boot-args at 1024 bytes rejected", a2x_nv_set(&nv, "boot-args", &root, big, A2X_BOOT_LINE_MAX) == 7, "rc");
	ARM("edge: boot-args at 1023 bytes accepted", a2x_nv_set(&nv, "boot-args", &root, big, A2X_BOOT_LINE_MAX - 1) == 0, "rc");
	len = 4;
	rc = a2x_nv_get(&nv, "boot-args", &root, buf, &len);
	ARM("FAILURE: caller buffer too small -> E2BIG and reports needed size", rc == 7 && len == A2X_BOOT_LINE_MAX - 1, "rc %d len %zu", rc, len);
	ARM("FAILURE: unknown GUID write still reaches store as its own namespace", a2x_nv_set(&nv, "DEADBEEF-0000-0000-0000-000000000000:thing", &root, "x", 1) == 0, "rc");
	len = sizeof(buf);
	ARM("  ...invisible under the Apple namespace", a2x_nv_get(&nv, "thing", &root, buf, &len) == 2, "rc");
	ARM("FAILURE: unprivileged write to ordinary var denied", a2x_nv_set(&nv, "foo", &user, "x", 1) == 1, "rc");
	ARM("FAILURE: unprivileged write to KernelOnly var denied even for admin", a2x_nv_set(&nv, "krn.x", &root, "x", 1) == 1, "rc");
	ARM("kernel may write KernelOnly var", a2x_nv_set(&nv, "krn.x", &kern, "x", 1) == 0, "rc");
	ARM("FAILURE: NeverDelete var cannot be deleted by admin", a2x_nv_set(&nv, "fm-spkeys", &kern, "k", 1) == 0 && a2x_nv_set(&nv, "fm-spkeys", &root, "", 0) == 1, "rc");
	ARM("FAILURE: bad bool payload rejected", a2x_nv_set(&nv, "auto-boot?", &root, "maybe", 5) == 22, "rc");
	ARM("bool 'true' accepted", a2x_nv_set(&nv, "auto-boot?", &root, "true", 4) == 0, "rc");
	ARM("FAILURE: entitlement-gated write denied without entitlement", a2x_nv_set(&nv, "BluetoothInfo", &root, "x", 1) == 1, "rc");
	ARM("entitlement-gated write allowed with entitlement", a2x_nv_set(&nv, "BluetoothInfo", &ent, "x", 1) == 0, "rc");
	ARM("delete of absent var is not an error", a2x_nv_set(&nv, "never-existed", &root, "", 0) == 0, "rc");
	fault_full = 1;
	ARM("FAILURE: firmware out of space surfaces as ENOSPC", a2x_nv_set(&nv, "newvar-a", &root, "1", 1) == 28, "rc");
	fault_full = 0;
	n = a2x_nv_enum(&nv, &user, count_cb, &rc, 100);
	ARM("enumeration with bounded count terminates", n >= 0, "n=%d", n);
	rc = 0; n = a2x_nv_enum(&nv, &root, count_cb, &rc, 2);
	ARM("FAILURE: enumeration over max_vars is cut off with error", n < 0, "n=%d", n);
	(void)cursor;
}

/* ---- SMBIOS ---- */
static void put16(uint8_t *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static int build_table(uint8_t *t)
{
	uint8_t *p = t;
	/* type 0 */
	p[0] = 0; p[1] = 0x18; put16(p + 2, 0); p[4] = 1; p[5] = 2; memset(p + 6, 0, 0x18 - 6); p += 0x18;
	memcpy(p, "Vendor\0V1\0\0", sizeof("Vendor\0V1\0\0") - 1); p += sizeof("Vendor\0V1\0\0") - 1;
	/* type 1 */
	p[0] = 1; p[1] = 0x1B; put16(p + 2, 1); p[4] = 1; p[5] = 2; p[6] = 3; p[7] = 4; memset(p + 8, 0xA5, 16); p[24] = 6; p[25] = 5; p[26] = 6; p += 0x1B;
	memcpy(p, "Apple Inc.\0Mac15,14\0 1.0\0C02ABC\0\0", sizeof("Apple Inc.\0Mac15,14\0 1.0\0C02ABC\0\0") - 1); p += sizeof("Apple Inc.\0Mac15,14\0 1.0\0C02ABC\0\0") - 1;
	/* type 2 */
	p[0] = 2; p[1] = 8; put16(p + 2, 2); p[4] = 1; p[5] = 2; p[6] = 3; p[7] = 4; p += 8;
	memcpy(p, "Board Mfr\0Mac-XYZ\0v2\0SN2\0\0", sizeof("Board Mfr\0Mac-XYZ\0v2\0SN2\0\0") - 1); p += sizeof("Board Mfr\0Mac-XYZ\0v2\0SN2\0\0") - 1;
	/* type 127 */
	p[0] = 127; p[1] = 4; put16(p + 2, 0x7F00); p += 4; p[0] = 0; p[1] = 0; p += 2;
	return (int)(p - t);
}
static void test_smbios(void)
{
	uint8_t t[512], eps[31], eps3[24];
	a2x_sm_info inf; a2x_sm_eps e; int len = build_table(t), rc, i;
	rc = a2x_sm_summarize(t, len, &inf);
	ARM("good table: 4 structures walked", rc == 4, "rc %d", rc);
	ARM("type 1 strings extracted", inf.have1 && !strcmp(inf.sys_mfr, "Apple Inc.") && !strcmp(inf.sys_product, "Mac15,14") && !strcmp(inf.sys_serial, "C02ABC"), "%s/%s/%s", inf.sys_mfr, inf.sys_product, inf.sys_serial);
	ARM("type 2 board id extracted", inf.have2 && !strcmp(inf.brd_product, "Mac-XYZ"), "%s", inf.brd_product);
	ARM("type 1 UUID captured", inf.have_uuid && inf.uuid[0] == 0xA5, "uuid");
	rc = a2x_sm_summarize(t, len - 5, &inf);
	ARM("FAILURE: truncated table -> negative error, earlier structures still parsed", rc < 0 && inf.have1, "rc %d have1 %d", rc, inf.have1);
	rc = a2x_sm_summarize(t, 3, &inf);
	ARM("FAILURE: 3-byte table -> truncated error", rc == A2X_SM_E_TRUNC, "rc %d", rc);
	{ uint8_t bad[16] = { 1, 2, 0, 0 };
	  ARM("FAILURE: structure length < 4 -> BADHDR", a2x_sm_summarize(bad, sizeof(bad), &inf) == A2X_SM_E_BADHDR, "rc"); }
	{ uint8_t bad[8] = { 1, 4, 0, 0, 'a', 'b', 'c', 'd' };
	  ARM("FAILURE: unterminated string set -> TRUNC (no overread)", a2x_sm_summarize(bad, sizeof(bad), &inf) == A2X_SM_E_TRUNC, "rc"); }
	{ char s[8]; a2x_sm_string(t + 0x18, t + len, 99, s, sizeof(s));
	  ARM("FAILURE: string index out of range -> empty string", s[0] == 0, "s"); }
	/* EPS 2.x */
	memset(eps, 0, sizeof(eps)); memcpy(eps, "_SM_", 4); eps[5] = 31; eps[6] = 3; eps[7] = 2;
	memcpy(eps + 16, "_DMI_", 5); put16(eps + 22, len); eps[24] = 0x00; eps[25] = 0x00; eps[26] = 0x10; eps[27] = 0; put16(eps + 28, 4);
	{ unsigned s = 0; for (i = 16; i < 31; i++) if (i != 21) s += eps[i]; eps[21] = (uint8_t)-s; }
	{ unsigned s = 0; for (i = 0; i < 31; i++) if (i != 4) s += eps[i]; eps[4] = (uint8_t)-s; }
	ARM("EPS 2.x parses", a2x_sm_eps_parse(eps, 31, &e) == 0 && !e.is3 && e.table_len == (uint32_t)len && e.table_addr == 0x100000 && e.count == 4, "len %u addr %llx", e.table_len, (unsigned long long)e.table_addr);
	eps[4] ^= 0x55;
	ARM("FAILURE: bad EPS checksum rejected", a2x_sm_eps_parse(eps, 31, &e) == A2X_SM_E_CSUM, "rc");
	eps[4] ^= 0x55; eps[16] = 'X';
	ARM("FAILURE: bad _DMI_ anchor rejected", a2x_sm_eps_parse(eps, 31, &e) != 0, "rc");
	ARM("FAILURE: short EPS rejected", a2x_sm_eps_parse(eps, 12, &e) == A2X_SM_E_SHORT, "rc");
	ARM("FAILURE: garbage anchor rejected", a2x_sm_eps_parse((const uint8_t *)"HELLOHELLOHELLOHELLOHELLOHELLOHELLO", 31, &e) == A2X_SM_E_ANCHOR, "rc");
	/* EPS 3.x */
	memset(eps3, 0, sizeof(eps3)); memcpy(eps3, "_SM3_", 5); eps3[6] = 24; eps3[7] = 3; eps3[8] = 6; eps3[12] = len; eps3[18] = 0x20;
	{ unsigned s = 0; for (i = 0; i < 24; i++) if (i != 5) s += eps3[i]; eps3[5] = (uint8_t)-s; }
	ARM("EPS 3.x parses", a2x_sm_eps_parse(eps3, 24, &e) == 0 && e.is3 && e.table_addr == 0x200000, "addr %llx", (unsigned long long)e.table_addr);
	eps3[12] = 0; eps3[13] = 0; eps3[14] = 0x20; /* 2 MiB > cap */
	{ unsigned s = 0; for (i = 0; i < 24; i++) if (i != 5) s += eps3[i]; eps3[5] = (uint8_t)-s; }
	ARM("FAILURE: absurd table size over cap rejected", a2x_sm_eps_parse(eps3, 24, &e) == A2X_SM_E_CAP, "rc");
}

int main(void)
{
	test_crc_and_hdr(); test_frame(); test_names(); test_nv(); test_smbios();
	printf("%d arms, %d failed\n", arms, fails);
	return fails ? 1 : 0;
}
