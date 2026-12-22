/*
 * irq27_core.h - table parsing and I/O APIC programming logic.
 *
 * Pure C with no kernel dependency, so the same object code is linked into
 * the kext and into the userspace selftest.
 *
 * Sources: ACPI specification (MADT, interrupt source override, HPET table
 * via the IA-PC HPET specification 1.0a), Intel 82093AA I/O APIC datasheet.
 */
#ifndef IRQ27_CORE_H
#define IRQ27_CORE_H

#include <stdint.h>
#include <stddef.h>

/* ---------------------------------------------------------------- errors */
enum irq27_err {
	IRQ27_OK = 0,
	IRQ27_E_SHORT,          /* buffer shorter than a table header */
	IRQ27_E_SIG,            /* wrong table signature */
	IRQ27_E_LEN,            /* table length field inconsistent */
	IRQ27_E_CSUM,           /* table checksum nonzero */
	IRQ27_E_TRUNC,          /* an entry has length < 2 or overruns table */
	IRQ27_E_NO_IOAPIC,      /* MADT lists no I/O APIC */
	IRQ27_E_TOO_MANY,       /* more I/O APICs or overrides than we hold */
	IRQ27_E_DUP_IOAPIC,     /* two I/O APIC entries share id or address */
	IRQ27_E_GSI_OVERLAP,    /* two I/O APICs claim the same GSI */
	IRQ27_E_NO_PIN,         /* GSI belongs to no I/O APIC */
	IRQ27_E_BAD_FLAGS,      /* reserved polarity/trigger encoding */
	IRQ27_E_NO_DEVICE,      /* I/O APIC registers read as absent */
	IRQ27_E_WINDOW,         /* vector window unusable */
	IRQ27_E_HPET_ADDR,      /* HPET base zero, unaligned, or not memory */
	IRQ27_E_ARG
};
const char *irq27_errname(int e);

/* ------------------------------------------------------------ ACPI tables */
#define IRQ27_MAX_IOAPIC 8
#define IRQ27_MAX_ISO    32
#define IRQ27_ACPI_HDR   36

struct irq27_ioapic_ent { uint8_t id; uint32_t addr; uint32_t gsi_base; };
struct irq27_iso_ent    { uint8_t bus; uint8_t src; uint32_t gsi; uint16_t flags; };

struct irq27_madt {
	uint32_t lapic_addr;                    /* after type-5 override */
	uint32_t flags;
	uint32_t n_cpu;                         /* enabled or online-capable */
	int      have_x2apic_ent;
	uint32_t n_ioapic;
	struct irq27_ioapic_ent ioapic[IRQ27_MAX_IOAPIC];
	uint32_t n_iso;
	struct irq27_iso_ent iso[IRQ27_MAX_ISO];
};

/* verify_csum: nonzero to enforce the byte-sum-zero rule. */
int irq27_madt_parse(const uint8_t *buf, size_t len, int verify_csum,
    struct irq27_madt *out);

/* pins[i] = redirection entries of out->ioapic[i], read from hardware. */
int irq27_gsi_validate(const struct irq27_madt *m, const uint32_t *pins);

struct irq27_route {
	uint32_t gsi;
	uint32_t ioapic;        /* index into madt->ioapic[] */
	uint32_t pin;           /* controller-local pin = gsi - gsi_base */
	uint8_t  level;         /* 1 = level, 0 = edge */
	uint8_t  active_low;
};
int irq27_route_gsi(const struct irq27_madt *m, const uint32_t *pins,
    uint32_t gsi, int level, int active_low, struct irq27_route *r);
/* ISA IRQ (bus 0) through the override table, then to a pin. */
int irq27_route_isa(const struct irq27_madt *m, const uint32_t *pins,
    uint8_t isa_irq, struct irq27_route *r);

/* HPET description table. */
struct irq27_hpet {
	uint64_t base;
	uint32_t block_id;
	uint32_t n_timers;
	int      counter64;
	int      legacy_route;
	uint16_t min_tick;
	uint8_t  seq;
};
int irq27_hpet_parse(const uint8_t *buf, size_t len, int verify_csum,
    struct irq27_hpet *out);

/* ---------------------------------------------- interrupt specifier format
 * A device nub publishes IOInterruptSpecifiers entries of 8 bytes,
 * little-endian: { u32 pin; u32 flags }.  Flags (interface contract):
 *   bit0 level triggered     bit1 shared (hint, not used for decisions)
 *   bit2 active low
 * A 4-byte specifier carries a pin only (edge, active high).
 */
#define IRQ27_SPEC_LEVEL   0x1u
#define IRQ27_SPEC_SHARED  0x2u
#define IRQ27_SPEC_LOW     0x4u
int irq27_spec_decode(const uint8_t *p, size_t len, uint32_t *pin,
    int *level, int *active_low);

/* ------------------------------------------------------------ I/O APIC */
struct irq27_io {                       /* register window accessor */
	void     (*wr)(void *ctx, uint32_t off, uint32_t v);
	uint32_t (*rd)(void *ctx, uint32_t off);
	void     *ctx;
};
#define IOAPIC_REGSEL 0x00
#define IOAPIC_WIN    0x10
#define IOAPIC_REG_ID  0x00
#define IOAPIC_REG_VER 0x01
#define IOAPIC_REG_RTE 0x10
#define IOAPIC_RTE_MASK   (1u << 16)
#define IOAPIC_RTE_LEVEL  (1u << 15)
#define IOAPIC_RTE_LOW    (1u << 13)
#define IOAPIC_MAX_PINS   240

/* Read version, derive pin count; fail if the window reads as absent. */
int irq27_ioapic_probe(const struct irq27_io *io, uint32_t *pins,
    uint32_t *version);
void irq27_rte_compose(uint32_t vector, int level, int active_low,
    int masked, uint32_t dest, uint32_t *lo, uint32_t *hi);
void irq27_ioapic_program(const struct irq27_io *io, uint32_t pin,
    uint32_t vector, int level, int active_low, int masked, uint32_t dest);
/* Mask or unmask by touching only the low word's mask bit. */
void irq27_ioapic_setmask(const struct irq27_io *io, uint32_t pin, int masked);
uint32_t irq27_ioapic_rte_lo(const struct irq27_io *io, uint32_t pin);

/* --------------------------------------------------------- vector window */
#define IRQ27_VEC_MIN    0x30u          /* above exceptions and legacy range */
#define IRQ27_VEC_LAPIC  0xD0u          /* kernel's local-vector block starts */
int irq27_window_check(uint32_t base, uint32_t limit);
/* Pins that fit inside [base, limit); the rest stay masked and unrouted. */
uint32_t irq27_usable_pins(uint32_t base, uint32_t limit, uint32_t pins);
/* Hot path: raw value from the platform (cpu<<8 | vector) to a pin, or -1. */
static inline int
irq27_vec_to_pin(uint32_t base, uint32_t usable, uint32_t raw)
{
	uint32_t v = raw & 0xFFu;
	uint32_t p = v - base;                  /* wraps when v < base */
	return (p < usable) ? (int)p : -1;
}

#endif
