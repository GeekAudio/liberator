/* irq27_selftest.c - userspace arms for irq27_core. Build: make selftest */
#include "irq27_core.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

static int fails, arms;
#define ARM(name, cond) do { arms++; if (cond) { printf("ok    %s\n", name); } \
	else { fails++; printf("FAIL  %s  (line %d)\n", name, __LINE__); } } while (0)

/* ------------------------------------------------- table builders */
static void put32(uint8_t *p, uint32_t v) { p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24; }
static void put16(uint8_t *p, uint16_t v) { p[0]=v; p[1]=v>>8; }
static void fix_csum(uint8_t *t, size_t n)
{
	uint8_t s = 0; size_t i;
	t[9] = 0;
	for (i = 0; i < n; i++) { s += t[i]; }
	t[9] = (uint8_t)(0 - s);
}
struct mb { uint8_t b[512]; size_t n; };
static void madt_begin(struct mb *m)
{
	memset(m, 0, sizeof(*m));
	memcpy(m->b, "APIC", 4);
	put32(m->b + 36, 0xFEE00000u);
	put32(m->b + 40, 1);
	m->n = 44;
}
static void add_lapic(struct mb *m, uint8_t id)
{
	uint8_t *e = m->b + m->n; e[0]=0; e[1]=8; e[2]=id; e[3]=id; put32(e+4, 1); m->n += 8;
}
static void add_ioapic(struct mb *m, uint8_t id, uint32_t addr, uint32_t gb)
{
	uint8_t *e = m->b + m->n; e[0]=1; e[1]=12; e[2]=id; put32(e+4, addr); put32(e+8, gb); m->n += 12;
}
static void add_iso(struct mb *m, uint8_t src, uint32_t gsi, uint16_t fl)
{
	uint8_t *e = m->b + m->n; e[0]=2; e[1]=10; e[2]=0; e[3]=src; put32(e+4, gsi); put16(e+8, fl); m->n += 10;
}
static void madt_end(struct mb *m) { put32(m->b + 4, (uint32_t)m->n); m->b[8] = 6; fix_csum(m->b, m->n); }

/* --------------------------------------------- fake 82093AA window */
struct fake {
	uint32_t sel, ver, id;
	uint32_t rte[256][2];
	int      present;
	unsigned writes;
};
static void f_wr(void *c, uint32_t off, uint32_t v)
{
	struct fake *f = c;
	if (off == IOAPIC_REGSEL) { f->sel = v & 0xFF; return; }
	if (off != IOAPIC_WIN) { return; }
	f->writes++;
	if (f->sel >= 0x10) { f->rte[(f->sel - 0x10) / 2][(f->sel - 0x10) & 1] = v; }
}
static uint32_t f_rd(void *c, uint32_t off)
{
	struct fake *f = c;
	if (!f->present) { return 0xFFFFFFFFu; }
	if (off != IOAPIC_WIN) { return 0; }
	if (f->sel == 0) { return f->id; }
	if (f->sel == 1) { return f->ver; }
	if (f->sel >= 0x10) { return f->rte[(f->sel - 0x10) / 2][(f->sel - 0x10) & 1]; }
	return 0;
}
static void fake_init(struct fake *f, int pins)
{
	memset(f, 0, sizeof(*f));
	f->present = 1;
	f->ver = 0x20 | ((uint32_t)(pins - 1) << 16);
	for (int i = 0; i < 256; i++) { f->rte[i][0] = IOAPIC_RTE_MASK; } /* firmware: masked */
}

int
main(int argc, char **argv)
{
	struct irq27_madt m;
	struct irq27_route r;
	struct mb b;
	uint32_t pins2[2] = { 24, 24 }, pins1[1] = { 24 };
	int rc;

	(void)argc; (void)argv;

	/* ---- MADT, success then failure, same builder */
	madt_begin(&b); add_lapic(&b, 0); add_lapic(&b, 1);
	add_ioapic(&b, 1, 0xFEC00000u, 0);
	add_iso(&b, 0, 2, 0); add_iso(&b, 9, 9, 0xF /* low+level */);
	madt_end(&b);
	rc = irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("well-formed MADT parses: 1 IOAPIC, 2 CPUs, 2 overrides",
	    rc == 0 && m.n_ioapic == 1 && m.n_cpu == 2 && m.n_iso == 2 &&
	    m.ioapic[0].addr == 0xFEC00000u);

	madt_begin(&b); add_lapic(&b, 0); madt_end(&b);
	rc = irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("MADT with zero IOAPICs reports NO_IOAPIC", rc == IRQ27_E_NO_IOAPIC);

	madt_begin(&b); add_lapic(&b, 0); add_ioapic(&b, 1, 0xFEC00000u, 0); madt_end(&b);
	b.b[b.n - 1] ^= 0x5A;                   /* corrupt a data byte, keep length */
	rc = irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("MADT with a flipped byte fails the checksum", rc == IRQ27_E_CSUM);
	rc = irq27_madt_parse(b.b, b.n, 0, &m);
	ARM("same corrupted MADT parses when checksum checking is off (guard is real)", rc == 0);

	madt_begin(&b); add_lapic(&b, 0); add_ioapic(&b, 1, 0xFEC00000u, 0);
	b.b[b.n] = 7; b.b[b.n + 1] = 0; b.n += 2;       /* entry with length 0 */
	madt_end(&b);
	rc = irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("entry of length 0 is TRUNC, not an endless loop", rc == IRQ27_E_TRUNC);

	madt_begin(&b); add_ioapic(&b, 1, 0xFEC00000u, 0);
	b.b[b.n] = 7; b.b[b.n + 1] = 200; b.n += 2;     /* entry overruns the table */
	madt_end(&b);
	rc = irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("entry longer than the remaining table is TRUNC", rc == IRQ27_E_TRUNC);

	madt_begin(&b); add_ioapic(&b, 1, 0xFEC00000u, 0); madt_end(&b);
	put32(b.b + 4, (uint32_t)b.n + 40); fix_csum(b.b, b.n);
	rc = irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("table length field beyond the buffer is LEN", rc == IRQ27_E_LEN);
	rc = irq27_madt_parse(b.b, 20, 1, &m);
	ARM("buffer shorter than a header is SHORT", rc == IRQ27_E_SHORT);

	madt_begin(&b); add_ioapic(&b, 1, 0xFEC00000u, 0); add_ioapic(&b, 1, 0xFEC01000u, 24); madt_end(&b);
	rc = irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("two IOAPICs with the same id are DUP_IOAPIC", rc == IRQ27_E_DUP_IOAPIC);

	/* ---- GSI ranges */
	madt_begin(&b); add_ioapic(&b, 1, 0xFEC00000u, 0); add_ioapic(&b, 2, 0xFEC01000u, 20); madt_end(&b);
	irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("overlapping GSI bases (0..23 vs 20..43) rejected",
	    irq27_gsi_validate(&m, pins2) == IRQ27_E_GSI_OVERLAP);
	madt_begin(&b); add_ioapic(&b, 1, 0xFEC00000u, 0); add_ioapic(&b, 2, 0xFEC01000u, 24); madt_end(&b);
	irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("adjacent GSI ranges (0..23, 24..47) accepted",
	    irq27_gsi_validate(&m, pins2) == 0);
	ARM("GSI 30 routes to IOAPIC 1 pin 6",
	    irq27_route_gsi(&m, pins2, 30, 1, 1, &r) == 0 && r.ioapic == 1 && r.pin == 6);
	ARM("GSI 48 (past every range) is NO_PIN",
	    irq27_route_gsi(&m, pins2, 48, 0, 0, &r) == IRQ27_E_NO_PIN);
	{ uint32_t bad[2] = { 0, 24 };
	  ARM("a controller reporting 0 pins is rejected, not skipped",
	      irq27_gsi_validate(&m, bad) == IRQ27_E_NO_DEVICE); }

	/* ---- interrupt source overrides */
	madt_begin(&b); add_ioapic(&b, 1, 0xFEC00000u, 0);
	add_iso(&b, 0, 2, 0);                   /* timer on GSI 2 */
	add_iso(&b, 9, 9, 0xF);                 /* SCI: active low, level */
	add_iso(&b, 10, 10, 0xD);               /* level, polarity 1 = active high */
	add_iso(&b, 5, 77, 0);                  /* override targets a pin nobody owns */
	add_iso(&b, 6, 6, 0x2);                 /* reserved polarity 2 */
	madt_end(&b);
	irq27_madt_parse(b.b, b.n, 1, &m);
	ARM("no override: ISA IRQ 1 -> pin 1 edge/high",
	    irq27_route_isa(&m, pins1, 1, &r) == 0 && r.pin == 1 && !r.level && !r.active_low);
	ARM("override IRQ0 -> pin 2 edge/high",
	    irq27_route_isa(&m, pins1, 0, &r) == 0 && r.pin == 2 && !r.level);
	ARM("override IRQ9 -> pin 9 level/low",
	    irq27_route_isa(&m, pins1, 9, &r) == 0 && r.pin == 9 && r.level && r.active_low);
	ARM("override flags 0xD = level but ACTIVE HIGH (polarity and trigger fields are independent)",
	    irq27_route_isa(&m, pins1, 10, &r) == 0 && r.level && !r.active_low);
	ARM("override to a missing pin (GSI 77) is NO_PIN, not a wild pin",
	    irq27_route_isa(&m, pins1, 5, &r) == IRQ27_E_NO_PIN);
	ARM("override with reserved polarity 2 is BAD_FLAGS",
	    irq27_route_isa(&m, pins1, 6, &r) == IRQ27_E_BAD_FLAGS);

	/* ---- HPET table */
	{
		uint8_t t[64]; struct irq27_hpet h;
		memset(t, 0, sizeof(t)); memcpy(t, "HPET", 4);
		put32(t + 4, 56); t[8] = 1;
		put32(t + 36, 0x8086A201u);             /* 64-bit, legacy, 3 timers */
		t[40] = 0; t[41] = 64; put32(t + 44, 0xFED00000u);
		t[52] = 0; put16(t + 53, 128);
		fix_csum(t, 56);
		rc = irq27_hpet_parse(t, 56, 1, &h);
		ARM("HPET table parses: base FED00000, 3 timers, 64-bit, legacy",
		    rc == 0 && h.base == 0xFED00000u && h.n_timers == 3 && h.counter64 && h.legacy_route);
		put32(t + 4, 55); fix_csum(t, 55);
		ARM("HPET length 55 (one byte short) is LEN", irq27_hpet_parse(t, 56, 1, &h) == IRQ27_E_LEN);
		put32(t + 4, 56); fix_csum(t, 56);
		ARM("HPET length 56 but buffer 40 is SHORT/LEN", irq27_hpet_parse(t, 40, 1, &h) != 0);
		t[40] = 1; fix_csum(t, 56);
		ARM("HPET base in I/O space is HPET_ADDR", irq27_hpet_parse(t, 56, 1, &h) == IRQ27_E_HPET_ADDR);
		t[40] = 0; put32(t + 44, 0); fix_csum(t, 56);
		ARM("HPET base 0 is HPET_ADDR", irq27_hpet_parse(t, 56, 1, &h) == IRQ27_E_HPET_ADDR);
		put32(t + 44, 0xFED00100u); fix_csum(t, 56);
		ARM("HPET base not 1 KiB aligned is HPET_ADDR", irq27_hpet_parse(t, 56, 1, &h) == IRQ27_E_HPET_ADDR);
		memcpy(t, "APIC", 4); put32(t + 44, 0xFED00000u); fix_csum(t, 56);
		ARM("wrong signature is SIG", irq27_hpet_parse(t, 56, 1, &h) == IRQ27_E_SIG);
	}

	/* ---- hardware access through the same code the kext runs */
	{
		struct fake f; struct irq27_io io = { f_wr, f_rd, &f };
		uint32_t pins = 0, ver = 0, lo, hi;

		fake_init(&f, 24);
		rc = irq27_ioapic_probe(&io, &pins, &ver);
		ARM("probe reads 24 pins, version 0x20", rc == 0 && pins == 24 && ver == 0x20);
		f.present = 0;
		ARM("absent window (reads all ones) is NO_DEVICE",
		    irq27_ioapic_probe(&io, &pins, &ver) == IRQ27_E_NO_DEVICE);
		f.present = 1;

		irq27_rte_compose(0x49, 0, 0, 1, 0, &lo, &hi);
		ARM("edge/high/masked vector 0x49 = 0x00010049, dest 0", lo == 0x00010049u && hi == 0);
		irq27_rte_compose(0x49, 1, 1, 0, 3, &lo, &hi);
		ARM("level/low/unmasked vector 0x49 dest 3 = 0xA049 / 0x03000000",
		    lo == 0x0000A049u && hi == 0x03000000u);

		fake_init(&f, 24);
		irq27_ioapic_program(&io, 9, 64 + 9, 1, 1, 1, 0);
		ARM("programming pin 9 masked leaves it masked with its vector",
		    (f.rte[9][0] & IOAPIC_RTE_MASK) && (f.rte[9][0] & 0xFF) == 73 && (f.rte[9][0] & IOAPIC_RTE_LEVEL));
		irq27_ioapic_setmask(&io, 9, 0);
		ARM("unmask touches only bit 16 of pin 9",
		    f.rte[9][0] == (73u | IOAPIC_RTE_LEVEL | IOAPIC_RTE_LOW) && f.rte[8][0] == IOAPIC_RTE_MASK &&
		    f.rte[10][0] == IOAPIC_RTE_MASK);
		irq27_ioapic_setmask(&io, 9, 1);
		ARM("mask puts it back", (f.rte[9][0] & IOAPIC_RTE_MASK) != 0);
	}

	/* ---- vector window and the hot-path map */
	ARM("window 64..112 accepted", irq27_window_check(64, 112) == 0);
	ARM("window below 0x30 rejected", irq27_window_check(0x10, 112) == IRQ27_E_WINDOW);
	ARM("window reaching into the kernel local-vector block rejected", irq27_window_check(64, 0xE0) == IRQ27_E_WINDOW);
	ARM("empty window rejected", irq27_window_check(80, 80) == IRQ27_E_WINDOW);
	ARM("120-pin IOAPIC in a 64..88 window routes only 24 pins",
	    irq27_usable_pins(64, 88, 120) == 24);
	ARM("24-pin IOAPIC in a 64..112 window routes all 24",
	    irq27_usable_pins(64, 112, 24) == 24);
	ARM("vector 73 -> pin 9", irq27_vec_to_pin(64, 24, 73) == 9);
	ARM("CPU number in bits 8+ is ignored: 0x0349 -> pin 9", irq27_vec_to_pin(64, 24, 0x349) == 9);
	ARM("vector 63 (below base) -> -1", irq27_vec_to_pin(64, 24, 63) == -1);
	ARM("vector 88 (first past the usable pins) -> -1", irq27_vec_to_pin(64, 24, 88) == -1);
	ARM("vector 87 (last usable) -> pin 23", irq27_vec_to_pin(64, 24, 87) == 23);
	ARM("vector 0xFF -> -1", irq27_vec_to_pin(64, 24, 0xFF) == -1);

	/* ---- specifiers as observed in the running system's registry */
	{
		const uint8_t sci[8] = { 9,0,0,0, 5,0,0,0 };
		const uint8_t link[8] = { 0x15,0,0,0, 7,0,0,0 };
		const uint8_t kbd[8] = { 1,0,0,0, 0,0,0,0 };
		const uint8_t p4[4] = { 4,0,0,0 };
		uint32_t pin; int lv, lo;
		ARM("observed SCI specifier <09000000 05000000> = pin 9 level active-low",
		    irq27_spec_decode(sci, 8, &pin, &lv, &lo) == 0 && pin == 9 && lv && lo);
		ARM("observed link specifier <15000000 07000000> = pin 21 level active-low",
		    irq27_spec_decode(link, 8, &pin, &lv, &lo) == 0 && pin == 21 && lv && lo);
		ARM("observed keyboard specifier = pin 1 edge active-high",
		    irq27_spec_decode(kbd, 8, &pin, &lv, &lo) == 0 && pin == 1 && !lv && !lo);
		ARM("4-byte specifier = pin only, edge/high",
		    irq27_spec_decode(p4, 4, &pin, &lv, &lo) == 0 && pin == 4 && !lv && !lo);
		ARM("a 6-byte specifier is rejected", irq27_spec_decode(sci, 6, &pin, &lv, &lo) == IRQ27_E_ARG);
	}

	/* ---- hot-path cost of the pure part (vector -> pin) */
	{
		struct timespec a, c; volatile int sink = 0; uint32_t i; double ns;
		clock_gettime(CLOCK_MONOTONIC, &a);
		for (i = 0; i < 100000000u; i++) { sink += irq27_vec_to_pin(64, 24, 64 + (i & 31)); }
		clock_gettime(CLOCK_MONOTONIC, &c);
		ns = ((c.tv_sec - a.tv_sec) * 1e9 + (c.tv_nsec - a.tv_nsec)) / 1e8;
		printf("info  vec_to_pin: %.2f ns per call (user space, includes loop)\n", ns);
		ARM("vec_to_pin costs under 20 ns", ns < 20.0);
	}

	printf("%s: %d arms, %d failed\n", fails ? "FAIL" : "PASS", arms, fails);
	return fails ? 1 : 0;
}
