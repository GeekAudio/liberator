/* irq27_core.c - see irq27_core.h */
#include "irq27_core.h"

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const uint8_t *p) { return rd32(p) | ((uint64_t)rd32(p + 4) << 32); }

const char *
irq27_errname(int e)
{
	switch (e) {
	case IRQ27_OK: return "ok";
	case IRQ27_E_SHORT: return "short";
	case IRQ27_E_SIG: return "bad-signature";
	case IRQ27_E_LEN: return "bad-length";
	case IRQ27_E_CSUM: return "bad-checksum";
	case IRQ27_E_TRUNC: return "truncated-entry";
	case IRQ27_E_NO_IOAPIC: return "no-ioapic";
	case IRQ27_E_TOO_MANY: return "too-many";
	case IRQ27_E_DUP_IOAPIC: return "duplicate-ioapic";
	case IRQ27_E_GSI_OVERLAP: return "gsi-overlap";
	case IRQ27_E_NO_PIN: return "no-such-pin";
	case IRQ27_E_BAD_FLAGS: return "bad-flags";
	case IRQ27_E_NO_DEVICE: return "no-device";
	case IRQ27_E_WINDOW: return "bad-vector-window";
	case IRQ27_E_HPET_ADDR: return "bad-hpet-address";
	case IRQ27_E_ARG: return "bad-argument";
	}
	return "?";
}

/* Common header check shared by MADT and HPET. */
static int
acpi_hdr(const uint8_t *buf, size_t len, const char *sig, uint32_t minlen,
    int verify_csum, uint32_t *tlen)
{
	uint32_t l, i;
	uint8_t sum = 0;

	if (buf == NULL || len < IRQ27_ACPI_HDR) {
		return IRQ27_E_SHORT;
	}
	for (i = 0; i < 4; i++) {
		if (buf[i] != (uint8_t)sig[i]) {
			return IRQ27_E_SIG;
		}
	}
	l = rd32(buf + 4);
	if (l < minlen || l > len) {
		return IRQ27_E_LEN;
	}
	if (verify_csum) {
		for (i = 0; i < l; i++) {
			sum = (uint8_t)(sum + buf[i]);
		}
		if (sum != 0) {
			return IRQ27_E_CSUM;
		}
	}
	*tlen = l;
	return IRQ27_OK;
}

int
irq27_madt_parse(const uint8_t *buf, size_t len, int verify_csum,
    struct irq27_madt *out)
{
	uint32_t tl, off, i, j;
	int rc;

	if (out == NULL) {
		return IRQ27_E_ARG;
	}
	for (i = 0; i < sizeof(*out); i++) {
		((uint8_t *)out)[i] = 0;
	}
	rc = acpi_hdr(buf, len, "APIC", IRQ27_ACPI_HDR + 8, verify_csum, &tl);
	if (rc) {
		return rc;
	}
	out->lapic_addr = rd32(buf + 36);
	out->flags = rd32(buf + 40);
	off = 44;
	while (off < tl) {
		uint8_t type, el;
		const uint8_t *e = buf + off;

		if (tl - off < 2) {
			return IRQ27_E_TRUNC;
		}
		type = e[0];
		el = e[1];
		/* length 0 would loop forever; overrun reads past the table */
		if (el < 2 || el > tl - off) {
			return IRQ27_E_TRUNC;
		}
		switch (type) {
		case 0:         /* processor local APIC */
			if (el < 8) { return IRQ27_E_TRUNC; }
			if (rd32(e + 4) & 3u) { out->n_cpu++; }
			break;
		case 9:         /* processor local x2APIC */
			if (el < 16) { return IRQ27_E_TRUNC; }
			out->have_x2apic_ent = 1;
			if (rd32(e + 8) & 3u) { out->n_cpu++; }
			break;
		case 1:         /* I/O APIC */
			if (el < 12) { return IRQ27_E_TRUNC; }
			if (out->n_ioapic >= IRQ27_MAX_IOAPIC) {
				return IRQ27_E_TOO_MANY;
			}
			out->ioapic[out->n_ioapic].id = e[2];
			out->ioapic[out->n_ioapic].addr = rd32(e + 4);
			out->ioapic[out->n_ioapic].gsi_base = rd32(e + 8);
			out->n_ioapic++;
			break;
		case 2:         /* interrupt source override */
			if (el < 10) { return IRQ27_E_TRUNC; }
			if (out->n_iso >= IRQ27_MAX_ISO) {
				return IRQ27_E_TOO_MANY;
			}
			out->iso[out->n_iso].bus = e[2];
			out->iso[out->n_iso].src = e[3];
			out->iso[out->n_iso].gsi = rd32(e + 4);
			out->iso[out->n_iso].flags = rd16(e + 8);
			out->n_iso++;
			break;
		case 5:         /* local APIC address override (64-bit) */
			if (el < 12) { return IRQ27_E_TRUNC; }
			out->lapic_addr = (uint32_t)rd64(e + 4);
			break;
		default:        /* NMI sources etc.: not needed here */
			break;
		}
		off += el;
	}
	if (out->n_ioapic == 0) {
		return IRQ27_E_NO_IOAPIC;
	}
	for (i = 0; i < out->n_ioapic; i++) {
		for (j = i + 1; j < out->n_ioapic; j++) {
			if (out->ioapic[i].id == out->ioapic[j].id ||
			    out->ioapic[i].addr == out->ioapic[j].addr) {
				return IRQ27_E_DUP_IOAPIC;
			}
		}
	}
	return IRQ27_OK;
}

int
irq27_gsi_validate(const struct irq27_madt *m, const uint32_t *pins)
{
	uint32_t i, j;

	if (m == NULL || pins == NULL || m->n_ioapic == 0) {
		return IRQ27_E_ARG;
	}
	for (i = 0; i < m->n_ioapic; i++) {
		if (pins[i] == 0 || pins[i] > IOAPIC_MAX_PINS) {
			return IRQ27_E_NO_DEVICE;
		}
	}
	for (i = 0; i < m->n_ioapic; i++) {
		for (j = i + 1; j < m->n_ioapic; j++) {
			uint64_t a0 = m->ioapic[i].gsi_base, a1 = a0 + pins[i];
			uint64_t b0 = m->ioapic[j].gsi_base, b1 = b0 + pins[j];
			if (a0 < b1 && b0 < a1) {
				return IRQ27_E_GSI_OVERLAP;
			}
		}
	}
	return IRQ27_OK;
}

int
irq27_route_gsi(const struct irq27_madt *m, const uint32_t *pins, uint32_t gsi,
    int level, int active_low, struct irq27_route *r)
{
	uint32_t i;

	if (m == NULL || pins == NULL || r == NULL) {
		return IRQ27_E_ARG;
	}
	for (i = 0; i < m->n_ioapic; i++) {
		uint32_t b = m->ioapic[i].gsi_base;
		if (gsi >= b && (gsi - b) < pins[i]) {
			r->gsi = gsi;
			r->ioapic = i;
			r->pin = gsi - b;
			r->level = level ? 1 : 0;
			r->active_low = active_low ? 1 : 0;
			return IRQ27_OK;
		}
	}
	return IRQ27_E_NO_PIN;
}

int
irq27_route_isa(const struct irq27_madt *m, const uint32_t *pins,
    uint8_t isa_irq, struct irq27_route *r)
{
	uint32_t i, gsi = isa_irq;
	int level = 0, low = 0;

	if (m == NULL) {
		return IRQ27_E_ARG;
	}
	for (i = 0; i < m->n_iso; i++) {
		if (m->iso[i].bus == 0 && m->iso[i].src == isa_irq) {
			uint16_t pol = m->iso[i].flags & 3u;
			uint16_t trg = (m->iso[i].flags >> 2) & 3u;
			/* 0 = conforms to bus (ISA: active high, edge) */
			if (pol == 2 || trg == 2) {
				return IRQ27_E_BAD_FLAGS;
			}
			gsi = m->iso[i].gsi;
			low = (pol == 3);
			level = (trg == 3);
			break;
		}
	}
	return irq27_route_gsi(m, pins, gsi, level, low, r);
}

int
irq27_hpet_parse(const uint8_t *buf, size_t len, int verify_csum,
    struct irq27_hpet *out)
{
	uint32_t tl, i;
	int rc;

	if (out == NULL) {
		return IRQ27_E_ARG;
	}
	for (i = 0; i < sizeof(*out); i++) {
		((uint8_t *)out)[i] = 0;
	}
	rc = acpi_hdr(buf, len, "HPET", 56, verify_csum, &tl);
	if (rc) {
		return rc;
	}
	out->block_id = rd32(buf + 36);
	/* Generic Address Structure at 40: space id, width, offset, access, addr */
	if (buf[40] != 0) {                      /* must be system memory */
		return IRQ27_E_HPET_ADDR;
	}
	out->base = rd64(buf + 44);
	if (out->base == 0 || (out->base & 0x3FFu) != 0) {
		return IRQ27_E_HPET_ADDR;       /* register block is 1 KiB */
	}
	out->seq = buf[52];
	out->min_tick = rd16(buf + 53);
	out->n_timers = ((out->block_id >> 8) & 0x1Fu) + 1u;
	out->counter64 = (out->block_id >> 13) & 1u;
	out->legacy_route = (out->block_id >> 15) & 1u;
	return IRQ27_OK;
}

int
irq27_spec_decode(const uint8_t *p, size_t len, uint32_t *pin, int *level,
    int *active_low)
{
	uint32_t fl = 0;

	if (p == NULL || (len != 4 && len != 8)) {
		return IRQ27_E_ARG;
	}
	*pin = rd32(p);
	if (len == 8) {
		fl = rd32(p + 4);
	}
	*level = (fl & IRQ27_SPEC_LEVEL) ? 1 : 0;
	*active_low = (fl & IRQ27_SPEC_LOW) ? 1 : 0;
	return IRQ27_OK;
}

/* ------------------------------------------------------------ I/O APIC */
static uint32_t
reg_rd(const struct irq27_io *io, uint32_t r)
{
	io->wr(io->ctx, IOAPIC_REGSEL, r);
	return io->rd(io->ctx, IOAPIC_WIN);
}
static void
reg_wr(const struct irq27_io *io, uint32_t r, uint32_t v)
{
	io->wr(io->ctx, IOAPIC_REGSEL, r);
	io->wr(io->ctx, IOAPIC_WIN, v);
}

int
irq27_ioapic_probe(const struct irq27_io *io, uint32_t *pins, uint32_t *version)
{
	uint32_t v = reg_rd(io, IOAPIC_REG_VER);
	uint32_t n;

	/* An unmapped or absent window reads all ones (or all zeros). */
	if (v == 0xFFFFFFFFu || v == 0) {
		return IRQ27_E_NO_DEVICE;
	}
	n = ((v >> 16) & 0xFFu) + 1u;
	if (n > IOAPIC_MAX_PINS) {
		return IRQ27_E_NO_DEVICE;
	}
	*pins = n;
	*version = v & 0xFFu;
	return IRQ27_OK;
}

void
irq27_rte_compose(uint32_t vector, int level, int active_low, int masked,
    uint32_t dest, uint32_t *lo, uint32_t *hi)
{
	/* delivery mode 000 fixed, destination mode 0 physical */
	*lo = (vector & 0xFFu) | (level ? IOAPIC_RTE_LEVEL : 0) |
	    (active_low ? IOAPIC_RTE_LOW : 0) | (masked ? IOAPIC_RTE_MASK : 0);
	*hi = (dest & 0xFFu) << 24;
}

void
irq27_ioapic_program(const struct irq27_io *io, uint32_t pin, uint32_t vector,
    int level, int active_low, int masked, uint32_t dest)
{
	uint32_t lo, hi;

	irq27_rte_compose(vector, level, active_low, 1 /* mask while writing */,
	    dest, &lo, &hi);
	reg_wr(io, IOAPIC_REG_RTE + 2 * pin, lo);       /* masked first */
	reg_wr(io, IOAPIC_REG_RTE + 2 * pin + 1, hi);
	if (!masked) {
		reg_wr(io, IOAPIC_REG_RTE + 2 * pin, lo & ~IOAPIC_RTE_MASK);
	}
}

void
irq27_ioapic_setmask(const struct irq27_io *io, uint32_t pin, int masked)
{
	uint32_t lo = reg_rd(io, IOAPIC_REG_RTE + 2 * pin);

	lo = masked ? (lo | IOAPIC_RTE_MASK) : (lo & ~IOAPIC_RTE_MASK);
	reg_wr(io, IOAPIC_REG_RTE + 2 * pin, lo);
}

uint32_t
irq27_ioapic_rte_lo(const struct irq27_io *io, uint32_t pin)
{
	return reg_rd(io, IOAPIC_REG_RTE + 2 * pin);
}

int
irq27_window_check(uint32_t base, uint32_t limit)
{
	if (base < IRQ27_VEC_MIN || limit <= base || limit > IRQ27_VEC_LAPIC) {
		return IRQ27_E_WINDOW;
	}
	return IRQ27_OK;
}

uint32_t
irq27_usable_pins(uint32_t base, uint32_t limit, uint32_t pins)
{
	uint32_t room = (limit > base) ? limit - base : 0;
	return pins < room ? pins : room;
}
