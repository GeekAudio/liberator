/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 (ported portions: MIT, see THIRD_PARTY.md) */
/*
 * Safe attach for AMD GPUs: the portable core. See nmx_amdgpu_safe.h for what each guard prevents.
 *
 * Builds two ways:
 *   kext:  through LinuxKPI with the rest of override/amd (nmx_amdgpu_safe_glue.c supplies the hooks);
 *   host:  -DNMX_SAFE_HOST, against tests/rdna4-sim. -DNMX_SAFE_OLD additionally compiles the waits, the reset
 *          decision and the ladder the way upstream amdgpu has them, as the negative control the tests must fail.
 *
 * Ported pieces, with credit (licences in THIRD_PARTY.md):
 *   - nmx_safe_poll / nmx_safe_poll_nonzero keep the semantics of amdgpu's psp_wait_for (amdgpu_psp.c) and
 *     __smu_cmn_poll_stat (smu_cmn.c), Copyright Advanced Micro Devices, Inc., MIT licence.
 *   - nmx_safe_preflight follows Cobalt64's PspLoader::preflight (src/navi48-bringup/src/psp.cpp, MIT,
 *     Copyright (c) 2026 Navi48-MacOS contributors) and psp_v14_0_is_sos_alive / soc24_need_reset_on_init.
 *   - the boot states are tinygrad AM's (tinygrad/runtime/support/am/amdev.py, MIT, Copyright (c) 2024 the tiny corp).
 *   - the PSP ready/status fields (MBOX_READY_MASK 0x80000000, MBOX_STATUS_MASK 0x0000FFFF) are psp_v14_0.c's.
 *   - the chip table's IDs come from libdrm's amdgpu.ids (MIT) and the IP versions from amdgpu_discovery.c (MIT).
 */
#include "nmx_amdgpu_safe.h"

#ifdef NMX_SAFE_HOST
#include <stdio.h>
#include <string.h>
#else
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/errno.h>
#endif

/* the host's own errno values on the host (macOS ETIME is 101, Linux's 62), LinuxKPI's in the kext */
#ifdef NMX_SAFE_HOST
#include <errno.h>
#endif
#define NMX_ETIME ETIME
#define NMX_ENODEV ENODEV
#define NMX_EIO EIO
#define NMX_ECANCELED ECANCELED
#define NMX_ENOENT ENOENT
#define NMX_EPERM EPERM
#define NMX_EINVAL EINVAL

#define PSP_READY_FLAG   0x80000000u   /* psp_v14_0.c MBOX_READY_FLAG */
#define PSP_STATUS_MASK  0x0000FFFFu   /* psp_v14_0.c MBOX_STATUS_MASK */
#define ALL_ONES         0xFFFFFFFFu
/*
 * Three all-ones reads in a row end a wait as a dead device. One can be a transient (a PCIe completion timeout);
 * three, one microsecond apart, cannot be a register that merely holds all ones, because none of the mailbox
 * registers these waits read is defined to hold that value while the firmware is alive.
 */
#define DEAD_READS       3
/* IP versions as one comparable number */
#define IPV(v) (((uint32_t)(v).major << 16) | ((uint32_t)(v).minor << 8) | (v).rev)
#define IPN(a, b, c) (((uint32_t)(a) << 16) | ((uint32_t)(b) << 8) | (c))

/* ---- names ------------------------------------------------------------------------------------------------------ */
const char *nmx_safe_res_name(enum nmx_safe_res r)
{
	static const char *const n[NMX_SAFE_RES_COUNT] = {
		"ok", "timeout", "device-gone", "firmware-nak", "aborted", "firmware-missing", "refused",
		"out-of-order", "failed",
	};
	return (unsigned)r < NMX_SAFE_RES_COUNT ? n[r] : "?";
}

const char *nmx_safe_stage_name(enum nmx_stage s)
{
	static const char *const n[NMX_ST_COUNT] = {
		"none", "preflight", "firmware", "reset-gate", "common", "gmc", "ih", "psp", "smu", "gfx", "sdma", "mes",
		"optional", "display", "late", "done",
	};
	return (unsigned)s < NMX_ST_COUNT ? n[s] : "?";
}

const char *nmx_safe_boot_name(enum nmx_boot_state b)
{
	switch (b) {
	case NMX_BOOT_DEAD: return "dead";
	case NMX_BOOT_UNPOSTED: return "unposted";
	case NMX_BOOT_COLD: return "cold";
	case NMX_BOOT_BL_BUSY: return "bootloader-busy";
	case NMX_BOOT_PROVISIONED: return "provisioned";
	case NMX_BOOT_APU: return "apu";
	default: return "unknown";
	}
}

enum nmx_stage nmx_safe_block_stage(enum nmx_block b)
{
	switch (b) {
	case NMX_BLK_COMMON: return NMX_ST_COMMON;
	case NMX_BLK_GMC: return NMX_ST_GMC;
	case NMX_BLK_IH: return NMX_ST_IH;
	case NMX_BLK_PSP: return NMX_ST_PSP;
	case NMX_BLK_SMU: return NMX_ST_SMU;
	case NMX_BLK_GFX: return NMX_ST_GFX;
	case NMX_BLK_SDMA: return NMX_ST_SDMA;
	case NMX_BLK_MES: return NMX_ST_MES;
	case NMX_BLK_DISPLAY: return NMX_ST_DISPLAY;
	default: return NMX_ST_OPTIONAL;
	}
}

int nmx_safe_errno(enum nmx_safe_res r)
{
	switch (r) {
	case NMX_SAFE_OK: return 0;
	case NMX_SAFE_ETIME: return -NMX_ETIME;
	case NMX_SAFE_EDEAD: return -NMX_ENODEV;
	case NMX_SAFE_ENAK: return -NMX_EIO;
	case NMX_SAFE_EABORT: return -NMX_ECANCELED;
	case NMX_SAFE_ENOFW: return -NMX_ENOENT;
	case NMX_SAFE_EREFUSED: return -NMX_EPERM;
	case NMX_SAFE_EORDER: return -NMX_EINVAL;
	default: return -NMX_EIO;
	}
}

/* ---- the ladder's shape ----------------------------------------------------------------------------------------- */
#define B(s) (1u << (s))
/*
 * What each hardware stage needs finished first, from amdgpu's own order (amdgpu_device_ip_init and the IP blocks'
 * hw_init dependencies): GMC needs the common block's doorbell/HDP setup; IH rings live in GMC-mapped memory; the
 * PSP takes interrupts and its rings through GMC/IH; the SMU firmware is loaded by the PSP; GFX needs SMU-enabled
 * clocks and RLC/CP firmware from the PSP; SDMA's firmware comes from the PSP and its power from the SMU; MES is
 * brought up through GFX's KIQ pipe (gfx_v12_0_cp_resume -> amdgpu_mes_kiq_hw_init).
 */
static __attribute__((unused)) uint32_t stage_needs(const struct nmx_safe_ctx *c, enum nmx_stage s)
{
	/* GC 10.3 and older have no MES block: queues are mapped through the KIQ on GFX, so nothing waits for MES */
	const uint32_t mes = c->has_mes ? B(NMX_ST_MES) : 0;
	/*
	 * Without a PSP (SI/CIK/VI) the driver loads firmware itself and the SMC block is power management only:
	 * amdgpu.dpm=0 leaves it out entirely, so the engines need IH, not SMU. With a PSP the SMU firmware comes
	 * through the PSP and the engines' clocks through the SMU, as before.
	 */
	const uint32_t power = c->has_psp ? B(NMX_ST_SMU) : B(NMX_ST_IH);

	switch (s) {
	case NMX_ST_COMMON: return B(NMX_ST_PREFLIGHT);
	case NMX_ST_GMC: return B(NMX_ST_COMMON);
	case NMX_ST_IH: return B(NMX_ST_GMC);
	case NMX_ST_PSP: return B(NMX_ST_IH);
	case NMX_ST_SMU: return c->has_psp ? B(NMX_ST_PSP) : B(NMX_ST_IH);
	case NMX_ST_GFX: return power;
	case NMX_ST_SDMA: return power;
	case NMX_ST_MES: return B(NMX_ST_GFX);
	case NMX_ST_OPTIONAL: return power;
	case NMX_ST_DISPLAY: return power;
	case NMX_ST_LATE: return B(NMX_ST_GFX) | B(NMX_ST_SDMA) | mes;
	default: return 0;
	}
}

/*
 * Time budgets, chosen by us, not read from AMD. Each is about three times amdgpu's own worst case for that stage
 * when every wait inside it succeeds slowly; a stage over budget is wedged, not slow. PSP: nine bootloader loads,
 * each two waits of up to ten 100 ms retries (psp_v14_0_wait_for_bootloader), plus the ring and one GPCOM command
 * per firmware image. GFX/MES: RLC autoload, up to 10 s on a measured card, well under.
 */
static uint64_t stage_budget_us(enum nmx_stage s)
{
	switch (s) {
	case NMX_ST_PREFLIGHT: return 5000000ull;
	case NMX_ST_FIRMWARE: return 0;    /* writes nothing; reading a dozen images off a cold disk can take seconds */
	case NMX_ST_RESET_GATE: return 15000000ull;
	case NMX_ST_COMMON: return 5000000ull;
	case NMX_ST_GMC: return 10000000ull;
	case NMX_ST_IH: return 5000000ull;
	case NMX_ST_PSP: return 60000000ull;
	case NMX_ST_SMU: return 20000000ull;
	case NMX_ST_GFX: return 30000000ull;
	case NMX_ST_SDMA: return 10000000ull;
	case NMX_ST_MES: return 30000000ull;
	case NMX_ST_OPTIONAL: return 20000000ull;
	case NMX_ST_DISPLAY: return 20000000ull;
	case NMX_ST_LATE: return 30000000ull;
	default: return 0;
	}
}

void nmx_safe_init(struct nmx_safe_ctx *c, const struct nmx_safe_hal *hal, const struct nmx_safe_policy *p)
{
	memset(c, 0, sizeof(*c));
	c->hal = *hal;
	c->policy = *p;
	if (c->policy.level >= 3)
		c->policy.allow_reset = true;
	c->stage = NMX_ST_NONE;
	c->step = "";
	c->boot = NMX_BOOT_UNKNOWN;
	c->active = true;
	c->has_mes = true;
	c->apu = false;
	c->has_psp = true;
}

static uint64_t now_us(struct nmx_safe_ctx *c)
{
	return c->hal.now_us ? c->hal.now_us(c->hal.cookie) : 0;
}

/* one line, written once: the first failure is the cause and the rest are its consequences */
static void record(struct nmx_safe_ctx *c, enum nmx_stage s, const char *step, enum nmx_safe_res r, const char *extra)
{
	if (__sync_lock_test_and_set(&c->recorded, 1))
		return;
	snprintf(c->line, sizeof(c->line),
		 "nmxgpu stage=%s step=%s result=%s boot=%s reg=0x%05x val=0x%08x t=%llums%s%s",
		 nmx_safe_stage_name(s), step ? step : "", nmx_safe_res_name(r), nmx_safe_boot_name(c->boot),
		 (unsigned)c->last_reg, (unsigned)c->last_val,
		 (unsigned long long)((now_us(c) - c->stage_start_us) / 1000ull), extra ? " " : "", extra ? extra : "");
	if (c->hal.record)
		c->hal.record(c->hal.cookie, c->line);
}

static __attribute__((unused)) void fail(struct nmx_safe_ctx *c, enum nmx_stage s, const char *step, enum nmx_safe_res r,
					 const char *extra)
{
	if (!c->failed) {
		c->failed = true;
		c->fail_res = r;
		c->fail_stage = s;
	}
	c->aborted = 1;
	record(c, s, step, r, extra);
}

bool nmx_safe_tick(struct nmx_safe_ctx *c)
{
#ifdef NMX_SAFE_OLD
	(void)c;
	return false;           /* upstream: no stage budget, nothing ends a stage from outside */
#else
	if (c->aborted)
		return true;
	if (c->stage == NMX_ST_NONE || c->stage_budget_us == 0)
		return false;
	if (now_us(c) - c->stage_start_us < c->stage_budget_us)
		return false;
	fail(c, c->stage, c->step, NMX_SAFE_EABORT, "budget");
	/*
	 * Order matters. Force-completing fences while CP/SDMA/MES may still run lets the init thread free what those
	 * fences protected (IB test buffers, GTT pages handed back to the VM) under a live DMA. amdgpu's own recovery
	 * resets the chip first; under the console it cannot, so the GPU's DMA is stopped first (bus mastering off,
	 * no further register access), and only then are the waiters released.
	 */
	if (c->hal.halt)
		c->hal.halt(c->hal.cookie);
	if (c->hal.on_abort)
		c->hal.on_abort(c->hal.cookie);
	return true;
#endif
}

enum nmx_safe_res nmx_safe_stage_begin(struct nmx_safe_ctx *c, enum nmx_stage s, const char *step)
{
#ifndef NMX_SAFE_OLD
	if (!c->active || c->runtime)
		return NMX_SAFE_OK;         /* after the attach (resume, recovery): amdgpu's own flow, no ladder */
	if (c->failed || c->aborted)
		return NMX_SAFE_EABORT;     /* the first failure stops the ladder; nothing after it runs */
	if ((c->done_mask & stage_needs(c, s)) != stage_needs(c, s)) {
		c->stage = s;
		c->step = step;
		c->stage_start_us = now_us(c);
		fail(c, s, step, NMX_SAFE_EORDER, "needs-earlier-stage");
		return NMX_SAFE_EORDER;
	}
#endif
	/* the watchdog reads these from another thread: no budget while the start time is stale */
	c->stage_budget_us = 0;
	__sync_synchronize();
	c->stage = s;
	c->step = step ? step : "";
	c->stage_start_us = now_us(c);
	__sync_synchronize();
	c->stage_budget_us = stage_budget_us(s);
	return NMX_SAFE_OK;
}

void nmx_safe_stage_absent(struct nmx_safe_ctx *c, enum nmx_stage s)
{
	c->done_mask |= B(s);
}

void nmx_safe_attach_done(struct nmx_safe_ctx *c, bool ok)
{
	c->stage_budget_us = 0;
	c->stage = NMX_ST_NONE;
	if (!ok)
		return;
	/* a later all-ones blip (a reset, BACO, a link retrain on resume) is a per-wait result from now on */
	c->runtime = true;
	c->aborted = 0;
	c->failed = false;
}

bool nmx_safe_pin_clocks(const struct nmx_safe_ctx *c)
{
#ifdef NMX_SAFE_OLD
	(void)c;
	return false;               /* upstream: a GPU with no display block has its memory clocks free */
#else
	return c->active && c->policy.console != NMX_CONSOLE_ELSEWHERE && !nmx_safe_block_enabled(c, NMX_BLK_DISPLAY);
#endif
}

bool nmx_safe_skip_fini(const struct nmx_safe_ctx *c, enum nmx_block b)
{
#ifdef NMX_SAFE_OLD
	(void)c; (void)b;
	return false;               /* upstream: every block tears down */
#else
	return c->active && c->failed && c->policy.console != NMX_CONSOLE_ELSEWHERE &&
	       (b == NMX_BLK_SMU || b == NMX_BLK_GMC);
#endif
}

enum nmx_safe_res nmx_safe_stage_end(struct nmx_safe_ctx *c, enum nmx_safe_res r)
{
	enum nmx_stage s = c->stage;

	if (!c->active)
		return r;
	/* a block that returned success after its budget ran out still counts as a failure: it was cut */
	if (r == NMX_SAFE_OK && c->aborted)
		r = NMX_SAFE_EABORT;
	if (r == NMX_SAFE_OK) {
		c->done_mask |= B(s);
	} else {
#ifndef NMX_SAFE_OLD
		fail(c, s, c->step, r, NULL);
#else
		/* upstream: the error goes back up the stack, nothing is recorded */
		if (!c->failed) {
			c->failed = true;
			c->fail_res = r;
			c->fail_stage = s;
		}
#endif
	}
	c->stage = NMX_ST_NONE;
	c->stage_budget_us = 0;
	return r;
}

void nmx_safe_note_fail(struct nmx_safe_ctx *c, enum nmx_stage s, const char *step, enum nmx_safe_res r)
{
	if (!c->active || r == NMX_SAFE_OK)
		return;
#ifdef NMX_SAFE_OLD
	if (!c->failed) {
		c->failed = true;
		c->fail_res = r;
		c->fail_stage = s;
	}
	(void)step;
#else
	c->stage_start_us = now_us(c);
	fail(c, s, step, r, NULL);
#endif
}

bool nmx_safe_block_enabled(const struct nmx_safe_ctx *c, enum nmx_block b)
{
#ifndef NMX_SAFE_OLD
	if (!c->active)
		return true;
	/*
	 * The display engine is the firmware's while it draws the Mac's console through this GPU: it is started only
	 * at the deliberate handover (level 3), or at the default level 1 when the console is on another GPU (the
	 * kext's own rule for publishing outputs). Level 2 is rendering only and never starts it.
	 */
	if (b == NMX_BLK_DISPLAY)
		return c->policy.level >= 3 || (c->policy.level == 1 && c->policy.console == NMX_CONSOLE_ELSEWHERE);
	if (b == NMX_BLK_MEDIA || b == NMX_BLK_VPE || b == NMX_BLK_UMSCH || b == NMX_BLK_ISP)
		return !c->policy.skip_optional;
#else
	(void)c; (void)b;
#endif
	return true;
}

/* ---- waits ------------------------------------------------------------------------------------------------------ */
static void note_wait(struct nmx_safe_ctx *c, enum nmx_safe_res r, uint32_t reg, uint32_t val)
{
	c->last_res = r;
	c->last_reg = reg;
	c->last_val = val;
	if (r == NMX_SAFE_EDEAD || r == NMX_SAFE_ENAK || r == NMX_SAFE_EABORT)
		c->polls_ended_early++;
}

enum nmx_safe_res nmx_safe_poll(struct nmx_safe_ctx *c, uint32_t reg, uint32_t want, uint32_t mask,
				bool check_changed, uint32_t timeout_us, uint32_t *out)
{
	uint32_t val = 0;
#ifdef NMX_SAFE_OLD
	/* psp_wait_for as upstream: usec_timeout iterations of read, compare, udelay(1) */
	uint32_t i;

	for (i = 0; i < timeout_us; i++) {
		val = c->hal.rreg(c->hal.cookie, reg);
		if (check_changed ? val != want : (val & mask) == want) {
			if (out) *out = val;
			return NMX_SAFE_OK;
		}
		c->hal.delay_us(c->hal.cookie, 1);
	}
	if (out) *out = val;
	note_wait(c, NMX_SAFE_ETIME, reg, val);
	return NMX_SAFE_ETIME;
#else
	const uint64_t t0 = now_us(c);
	const uint64_t cap = (uint64_t)timeout_us * 4u + 1000u;
	/*
	 * Only the response mailboxes (C2PMSG_64/101/33 waited on with mask 0x8000FFFF for "flag set, status zero")
	 * carry a final status. psp_v13_0_wait_for_bootloader waits on C2PMSG_35 with mask 0xFFFFFFFF, whose low bits
	 * pass through transitional values: that wait must ride them out as upstream does.
	 */
	const bool nak_check = !check_changed && mask == (PSP_READY_FLAG | PSP_STATUS_MASK) && want == PSP_READY_FLAG;
	unsigned ones = 0;
	uint64_t i;
	enum nmx_safe_res r;

	/* already aborted: return without touching last_*, which hold the wait that caused the abort */
	if (c->aborted)
		return NMX_SAFE_EABORT;
	for (i = 0;; i++) {
		val = c->hal.rreg(c->hal.cookie, reg);
		if (val == ALL_ONES) {
			/* never a match: all ones has the ready bit of every mask set */
			if (++ones >= DEAD_READS) {
				r = NMX_SAFE_EDEAD;
				if (!c->runtime)
					c->aborted = 1;     /* during the attach nothing later can succeed on it */
				break;
			}
		} else {
			ones = 0;
			if (check_changed ? val != want : (val & mask) == want) {
				if (out) *out = val;
				return NMX_SAFE_OK;
			}
			if (nak_check && (val & PSP_READY_FLAG) && (val & PSP_STATUS_MASK)) {
				r = NMX_SAFE_ENAK;
				break;
			}
		}
		if (nmx_safe_tick(c)) {
			r = NMX_SAFE_EABORT;
			break;
		}
		/*
		 * Upstream ends after timeout_us iterations of read + udelay(1), which takes 1.5-3x the nominal time on
		 * real MMIO. Never end sooner than that: both its iteration count and the nominal wall time must have
		 * passed. Upper bounds: four times the nominal wall time, and an iteration cap for a clock that stops.
		 */
		if ((i + 1 >= timeout_us && now_us(c) - t0 >= timeout_us) || now_us(c) - t0 >= (uint64_t)timeout_us * 4u ||
		    i >= cap) {
			r = NMX_SAFE_ETIME;
			break;
		}
		c->hal.delay_us(c->hal.cookie, 1);
	}
	if (out) *out = val;
	note_wait(c, r, reg, val);
	return r;
#endif
}

uint32_t nmx_safe_poll_nonzero(struct nmx_safe_ctx *c, uint32_t reg, uint32_t timeout_us)
{
	uint32_t val = 0;
#ifdef NMX_SAFE_OLD
	uint32_t i;

	for (i = 0; i < timeout_us; i++) {
		val = c->hal.rreg(c->hal.cookie, reg);
		if (val != 0)
			return val;     /* upstream: all ones is a "response" (and reads as an unknown status) */
		c->hal.delay_us(c->hal.cookie, 1);
	}
	note_wait(c, NMX_SAFE_ETIME, reg, val);
	return 0;
#else
	if (nmx_safe_poll(c, reg, 0, ALL_ONES, true, timeout_us, &val) != NMX_SAFE_OK)
		return 0;   /* no response; smu_cmn reports SMU_RESP_NONE as a timeout */
	return val;
#endif
}

/* ---- before the first write ------------------------------------------------------------------------------------- */
enum nmx_boot_state nmx_safe_preflight(struct nmx_safe_ctx *c, const struct nmx_safe_regs *r, uint32_t bl_wait_us)
{
	uint32_t v35, v81, fbb, fbt;

	if (nmx_safe_stage_begin(c, NMX_ST_PREFLIGHT, "read") != NMX_SAFE_OK)
		return c->boot;
	if (!c->has_psp) {
		/*
		 * SI/CIK/VI: no PSP to ask. CONFIG_MEMSIZE is what amdgpu_device_need_post reads (si/cik/vi
		 * get_config_memsize): all ones is a dead device, zero an unposted card, anything else a posted one.
		 * Whether an earlier driver left the SMC running is amdgpu's own reset-on-init check (cik/vi:
		 * SMC_SYSCON_CLOCK_CNTL_0, through the SMC index register), which the reset gate then decides on.
		 */
		const uint32_t m = c->hal.rreg(c->hal.cookie, r->config_memsize);

		c->last_reg = r->config_memsize;
		c->last_val = m;
		if (m == ALL_ONES) {
			c->boot = NMX_BOOT_DEAD;
			nmx_safe_stage_end(c, NMX_SAFE_EDEAD);
			return c->boot;
		}
		c->boot = m == 0 ? NMX_BOOT_UNPOSTED : NMX_BOOT_COLD;
		nmx_safe_stage_end(c, NMX_SAFE_OK);
		return c->boot;
	}
	v35 = c->hal.rreg(c->hal.cookie, r->mp0_c2pmsg_35);
	v81 = c->hal.rreg(c->hal.cookie, r->mp0_c2pmsg_81);
	fbb = c->hal.rreg(c->hal.cookie, r->mmhub_fb_base);
	fbt = c->hal.rreg(c->hal.cookie, r->mmhub_fb_top);
	c->last_reg = r->mp0_c2pmsg_81;
	c->last_val = v81;
	if (v35 == ALL_ONES && v81 == ALL_ONES && fbb == ALL_ONES && fbt == ALL_ONES) {
		c->boot = NMX_BOOT_DEAD;
		nmx_safe_stage_end(c, NMX_SAFE_EDEAD);
		return c->boot;
	}
	/*
	 * FB_LOCATION_BASE/TOP bits 23:0 are the frame buffer window in 16 MiB units, set when the VBIOS/GOP posts the
	 * card. Cobalt64 refuses an unposted card; amdgpu posts it itself (amdgpu_device_need_post -> atom asic_init).
	 * amdgpu is followed: the state is noted and the attach continues.
	 */
	if (((fbb & 0xFFFFFFu) == 0 && (fbt & 0xFFFFFFu) == 0) || (fbt & 0xFFFFFFu) < (fbb & 0xFFFFFFu)) {
		c->boot = NMX_BOOT_UNPOSTED;
	} else if (v81 != 0 && c->apu) {
		/* an APU's PSP is started by the platform firmware before any driver; amdgpu does not reset APUs on init
		   (soc21/nv need_reset_on_init return false for AMD_IS_APU) */
		c->boot = NMX_BOOT_APU;
	} else if (v81 != 0) {
		/* nonzero sign of life is "alive" in amdgpu (psp_v14_0_is_sos_alive); not bit 31 */
		c->boot = NMX_BOOT_PROVISIONED;
	} else if (v35 & PSP_READY_FLAG) {
		c->boot = NMX_BOOT_COLD;
	} else {
		enum nmx_safe_res w = nmx_safe_poll(c, r->mp0_c2pmsg_35, PSP_READY_FLAG, PSP_READY_FLAG, false, bl_wait_us,
						    NULL);
		if (w == NMX_SAFE_EDEAD) {
			c->boot = NMX_BOOT_DEAD;
			nmx_safe_stage_end(c, NMX_SAFE_EDEAD);
			return c->boot;
		}
		/* still busy is not a failure here: amdgpu's PSP block waits for the bootloader again, bounded */
		c->boot = w == NMX_SAFE_OK ? NMX_BOOT_COLD : NMX_BOOT_BL_BUSY;
	}
	nmx_safe_stage_end(c, NMX_SAFE_OK);
	return c->boot;
}

static const char *method_name(enum nmx_reset_method m)
{
	switch (m) {
	case NMX_RESET_MODE1: return "mode1";
	case NMX_RESET_MODE2: return "mode2";
	case NMX_RESET_BACO: return "baco";
	case NMX_RESET_PCI: return "pci";
	case NMX_RESET_SOFT: return "soft";
	default: return "other";
	}
}

enum nmx_safe_res nmx_safe_reset_gate(struct nmx_safe_ctx *c, enum nmx_reset_method m)
{
#ifdef NMX_SAFE_OLD
	(void)c; (void)m; (void)method_name;
	return NMX_SAFE_OK;     /* upstream: always reset when need_reset_on_init says so */
#else
	const bool console_here = c->policy.console != NMX_CONSOLE_ELSEWHERE;
	/* a GFX-only mode 2 (soc15 on MP1 12.0.x: Renoir-class) or a soft reset leaves DCN scanning out */
	const bool keeps_display = m == NMX_RESET_MODE2 || m == NMX_RESET_SOFT;
	char extra[64];
	enum nmx_safe_res r;

	r = nmx_safe_stage_begin(c, NMX_ST_RESET_GATE, method_name(m));
	if (r != NMX_SAFE_OK && c->active)
		return r;
	if (console_here && !keeps_display && !c->policy.allow_reset) {
		c->stage_start_us = now_us(c);
		c->stage = NMX_ST_RESET_GATE;
		snprintf(extra, sizeof(extra), "method=%s console=%s", method_name(m),
			 c->policy.console == NMX_CONSOLE_ON_GPU ? "on-gpu" : "unknown");
		fail(c, NMX_ST_RESET_GATE, "reset-on-init", NMX_SAFE_EREFUSED, extra);
		c->stage = NMX_ST_NONE;
		return NMX_SAFE_EREFUSED;
	}
	/* allowed: the stage stays open over amdgpu's reset; the glue ends it with the reset's result */
	return NMX_SAFE_OK;
#endif
}

/* ---- chips ------------------------------------------------------------------------------------------------------ */
#define V(a, b, c) { a, b, c }
/*
 * IP versions as amdgpu's discovery reports them for each die (DCN 4.1.0 is reported and remapped to 4.0.1 in
 * amdgpu_discovery.c). The kext replaces GC/MP0/MP1/SDMA/DCN with the card's own discovery table before choosing
 * firmware, so these rows matter for the log, the tests and a card whose discovery fails.
 * Sources: libdrm amdgpu.ids and Mesa amdgpu_devices.c (IDs), Linux amdgpu (versions and legacy names), and a
 * measured R9700. Not read from a card: Navi 44's DCN, the Navi 32/33 MP pairing (13.0.10 / 13.0.7) and the APUs'
 * SDMA/DCN; discovery decides on a real card. Device ranges follow AMD's per-die blocks of 32 IDs.
 */
#define DG(f, l, rev, name, die, tgt, fam, gc, mp, sdma, dcn, ok, why) \
	{ f, l, rev, name, die, tgt, fam, false, NULL, gc, mp, mp, sdma, dcn, ok, why }
#define APU(f, rev, name, die, tgt, fam, gc, mp, sdma, dcn, ok, why) \
	{ f, f, rev, name, die, tgt, fam, true, NULL, gc, mp, mp, sdma, dcn, ok, why }
/* GCN 1-3 have no IP discovery: amdgpu picks every image by its chip name (asic_type), so the row carries it */
#define Z0 { 0, 0, 0 }
#define GCN(f, l, name, die, tgt, fam, fw, apu) \
	{ f, l, 0xFF, name, die, tgt, fam, apu, fw, Z0, Z0, Z0, Z0, Z0, true, NULL }
/* Vega APUs: IP versions from amdgpu_discovery.c's legacy table (Raven) and IP discovery (Renoir class) */
#define V9A(f, name, die, tgt, gc, mp0, mp1, sdma, dcn) \
	{ f, f, 0xFF, name, die, tgt, NMX_FAM_GFX9_APU, true, NULL, gc, mp0, mp1, sdma, dcn, true, NULL }

static const struct nmx_amd_chip chips[] = {
	/* RDNA 4. Linux 6.16 loads "kicker" PSP/SMU/RLC/IMU firmware for 7551 rev C8 (amdgpu_is_kicker_fw); the amdgpu
	   this port forks predates that selection, so the plain firmware would be loaded: refused until it learns it */
	DG(0x7551, 0x7551, 0xC8, "AMD Radeon AI PRO R9600D", "Navi 48", "gfx1201", NMX_FAM_GFX12,
	   V(12,0,1), V(14,0,3), V(7,0,1), V(4,0,1), false, "needs kicker firmware, not selected by this amdgpu"),
	DG(0x7550, 0x755F, 0xFF, "AMD Radeon RX 9070 / 9070 XT / 9070 GRE / AI PRO R9700", "Navi 48", "gfx1201",
	   NMX_FAM_GFX12, V(12,0,1), V(14,0,3), V(7,0,1), V(4,0,1), true, NULL),
	DG(0x7590, 0x759F, 0xFF, "AMD Radeon RX 9060 / 9060 XT / 9050", "Navi 44", "gfx1200", NMX_FAM_GFX12,
	   V(12,0,0), V(14,0,2), V(7,0,0), V(4,0,1), true, NULL),
	/* RDNA 3. Linux 6.16's kicker list also names 744B rev 00 (Pro W7900D): the same selection this amdgpu lacks */
	DG(0x744B, 0x744B, 0x00, "AMD Radeon Pro W7900D", "Navi 31", "gfx1100", NMX_FAM_GFX11,
	   V(11,0,0), V(13,0,0), V(6,0,0), V(3,2,0), false, "needs kicker firmware, not selected by this amdgpu"),
	DG(0x7440, 0x745F, 0xFF, "AMD Radeon RX 7900 XTX / XT / GRE, Pro W7900 / W7800", "Navi 31", "gfx1100",
	   NMX_FAM_GFX11, V(11,0,0), V(13,0,0), V(6,0,0), V(3,2,0), true, NULL),
	DG(0x7460, 0x747F, 0xFF, "AMD Radeon RX 7800 XT / 7700 XT / 7700, Pro W7700", "Navi 32", "gfx1101",
	   NMX_FAM_GFX11, V(11,0,3), V(13,0,10), V(6,0,3), V(3,2,0), true, NULL),
	DG(0x7480, 0x749F, 0xFF, "AMD Radeon RX 7600 / 7600 XT / 7650 GRE, Pro W7600 / W7500", "Navi 33", "gfx1102",
	   NMX_FAM_GFX11, V(11,0,2), V(13,0,7), V(6,0,2), V(3,2,1), true, NULL),
	/* RDNA 3 / 3.5 APUs */
	APU(0x15BF, 0xFF, "AMD Radeon 780M / 760M (Phoenix)", "Phoenix", "gfx1103", NMX_FAM_GFX11,
	    V(11,0,1), V(13,0,4), V(6,0,1), V(3,1,4), true, NULL),
	APU(0x15C8, 0xFF, "AMD Radeon 740M (Phoenix 2)", "Phoenix", "gfx1103", NMX_FAM_GFX11,
	    V(11,0,4), V(13,0,11), V(6,0,1), V(3,1,4), true, NULL),
	APU(0x150E, 0xFF, "AMD Radeon 890M / 880M (Strix Point)", "Strix Point", "gfx1150", NMX_FAM_GFX11,
	    V(11,5,0), V(14,0,0), V(6,1,0), V(3,5,0), true, NULL),
	/* Strix Halo and Krackan Point: GC 11.5.1 / 11.5.2. IDs and marketing names from libdrm amdgpu.ids (1586: Radeon
	   8060S / 8050S / 8040S; 1114: Radeon 860M / 840M); versions from the firmware Linux 6.14 requests for them
	   (gc_11_5_1/2_*, psp_14_0_1/4_toc, sdma_6_1_1/2, dcn_3_5_1_dmcub). Discovery decides on a real card. */
	APU(0x1586, 0xFF, "AMD Radeon 8060S / 8050S / 8040S (Strix Halo)", "Strix Halo", "gfx1151", NMX_FAM_GFX11,
	    V(11,5,1), V(14,0,1), V(6,1,1), V(3,5,1), true, NULL),
	APU(0x1114, 0xFF, "AMD Radeon 860M / 840M (Krackan Point)", "Krackan Point", "gfx1152", NMX_FAM_GFX11,
	    V(11,5,2), V(14,0,4), V(6,1,2), V(3,5,1), true, NULL),
	/* Phoenix refreshes (amdgpu.ids 1900-1902: Radeon 780M / 760M, 740M, 840M): the Phoenix and Phoenix 2 dies */
	APU(0x1900, 0xFF, "AMD Radeon 780M / 760M (Phoenix refresh)", "Phoenix", "gfx1103", NMX_FAM_GFX11,
	    V(11,0,1), V(13,0,4), V(6,0,1), V(3,1,4), true, NULL),
	APU(0x1901, 0xFF, "AMD Radeon 740M (Phoenix 2 refresh)", "Phoenix 2", "gfx1103", NMX_FAM_GFX11,
	    V(11,0,4), V(13,0,11), V(6,0,1), V(3,1,4), true, NULL),
	APU(0x1902, 0xFF, "AMD Radeon 840M (Phoenix 2 refresh)", "Phoenix 2", "gfx1103", NMX_FAM_GFX11,
	    V(11,0,4), V(13,0,11), V(6,0,1), V(3,1,4), true, NULL),
	/* RDNA 2 discrete: Apple's AMDRadeonX6000 drives some Navi 21/23 IDs (nmx_amd_apple_native), the rest are ours */
	DG(0x73A0, 0x73BF, 0xFF, "AMD Radeon RX 6800 / 6800 XT / 6900 XT / 6950 XT, Pro W6800", "Navi 21", "gfx1030",
	   NMX_FAM_GFX103, V(10,3,0), V(11,0,7), V(5,2,0), V(3,0,0), true, NULL),
	DG(0x73C0, 0x73DF, 0xFF, "AMD Radeon RX 6700 / 6700 XT / 6750 XT / 6800M", "Navi 22", "gfx1031",
	   NMX_FAM_GFX103, V(10,3,2), V(11,0,11), V(5,2,2), V(3,0,2), true, NULL),
	DG(0x73E0, 0x73FF, 0xFF, "AMD Radeon RX 6600 / 6600 XT / 6650 XT, Pro W6600", "Navi 23", "gfx1032",
	   NMX_FAM_GFX103, V(10,3,4), V(11,0,12), V(5,2,4), V(3,0,3), true, NULL),
	DG(0x7420, 0x743F, 0xFF, "AMD Radeon RX 6400 / 6500 XT, Pro W6400", "Navi 24", "gfx1034",
	   NMX_FAM_GFX103, V(10,3,5), V(11,0,13), V(5,2,5), V(3,0,3), true, NULL),
	/* RDNA 2 APUs */
	APU(0x1681, 0xFF, "AMD Radeon 680M / 660M (Rembrandt)", "Rembrandt", "gfx1035", NMX_FAM_GFX103,
	    V(10,3,3), V(13,0,3), V(5,2,3), V(3,1,2), true, NULL),
	APU(0x164E, 0xFF, "AMD Radeon Graphics (Raphael, Ryzen 7000 desktop)", "Raphael", "gfx1036", NMX_FAM_GFX103,
	    V(10,3,6), V(13,0,5), V(5,2,6), V(3,1,5), true, NULL),
	APU(0x1506, 0xFF, "AMD Radeon 610M (Mendocino)", "Mendocino", "gfx1037", NMX_FAM_GFX103,
	    V(10,3,7), V(13,0,8), V(5,2,7), V(3,1,6), true, NULL),
	APU(0x163F, 0xFF, "AMD Custom GPU 0405 (Van Gogh)", "Van Gogh", "gfx1033", NMX_FAM_GFX103,
	    V(10,3,1), V(11,5,0), V(5,2,1), V(3,0,1), false, "Van Gogh is a handheld APU; not a macOS target, untested"),
	/* Vega APUs (GC 9). Raven2 shares 15DD with Raven: amdgpu tells them apart by the chip's own revision and
	   reports GC 9.2.2, which the kext takes from discovery before naming firmware */
	V9A(0x15DD, "AMD Radeon Vega 3-11 (Raven / Raven2)", "Raven", "gfx902", V(9,1,0), V(10,0,0), V(10,0,0),
	    V(4,1,0), V(1,0,0)),
	V9A(0x15D8, "AMD Radeon Vega 3-11 (Picasso)", "Picasso", "gfx902", V(9,1,0), V(10,0,0), V(10,0,0), V(4,1,0),
	    V(1,0,0)),
	V9A(0x1636, "AMD Radeon Graphics (Renoir)", "Renoir", "gfx90c", V(9,3,0), V(12,0,1), V(12,0,0), V(4,1,2),
	    V(2,1,0)),
	V9A(0x164C, "AMD Radeon Graphics (Lucienne)", "Lucienne", "gfx90c", V(9,3,0), V(12,0,1), V(12,0,0), V(4,1,2),
	    V(2,1,0)),
	V9A(0x1638, "AMD Radeon Graphics (Cezanne)", "Cezanne", "gfx90c", V(9,3,0), V(12,0,1), V(12,0,0), V(4,1,2),
	    V(2,1,0)),
	V9A(0x15E7, "AMD Radeon Graphics (Barcelo)", "Barcelo", "gfx90c", V(9,3,0), V(12,0,1), V(12,0,0), V(4,1,2),
	    V(2,1,0)),
	/* Compute accelerators (libdrm amdgpu.ids Instinct): no display engine, no graphics queue, no Vulkan target */
#define NODISPLAY(f, l, name) DG(f, l, 0xFF, name, "CDNA", "-", NMX_FAM_GFX9_APU, V(9,4,0), V(0,0,0), V(0,0,0), \
	V(0,0,0), false, "compute accelerator with no display engine; not a macOS graphics target")
	NODISPLAY(0x738C, 0x738C, "AMD Instinct MI100"),
	NODISPLAY(0x7408, 0x7410, "AMD Instinct MI200 series"),
	NODISPLAY(0x74A0, 0x74BF, "AMD Instinct MI300 series"),
	NODISPLAY(0x75A0, 0x75BF, "AMD Instinct MI350 series"),
	/* GCN 3/4, Volcanic Islands. Apple's drivers match most Polaris 10/11 IDs (nmx_amd_apple_native leaves those to
	   them); Polaris 12, Vega M, Tonga, Fiji and the APUs are not matched on macOS 26 */
	GCN(0x6900, 0x690F, "AMD Radeon R7 M260/M265 (Topaz)", "Topaz", "gfx802", NMX_FAM_GFX8, "topaz", false),
	GCN(0x6920, 0x693F, "AMD Radeon R9 285/380/380X (Tonga)", "Tonga", "gfx802", NMX_FAM_GFX8, "tonga", false),
	GCN(0x7300, 0x730F, "AMD Radeon R9 Fury / Fury X / Nano (Fiji)", "Fiji", "gfx803", NMX_FAM_GFX8, "fiji", false),
	GCN(0x67C0, 0x67DF, "AMD Radeon RX 470/480/570/580/590 (Polaris 10/20/30)", "Polaris 10", "gfx803", NMX_FAM_GFX8,
	    "polaris10", false),
	GCN(0x67E0, 0x67FF, "AMD Radeon RX 460/560 (Polaris 11/21)", "Polaris 11", "gfx803", NMX_FAM_GFX8, "polaris11",
	    false),
	GCN(0x6FDF, 0x6FDF, "AMD Radeon RX 590 GME (Polaris 20)", "Polaris 10", "gfx803", NMX_FAM_GFX8, "polaris10", false),
	GCN(0x6980, 0x699F, "AMD Radeon RX 540/550 (Polaris 12, Lexa)", "Polaris 12", "gfx803", NMX_FAM_GFX8, "polaris12",
	    false),
	GCN(0x694C, 0x694F, "AMD Radeon RX Vega M (Polaris 22)", "Vega M", "gfx803", NMX_FAM_GFX8, "vegam", false),
	GCN(0x9870, 0x9877, "AMD Radeon R5-R7 (Carrizo)", "Carrizo", "gfx801", NMX_FAM_GFX8, "carrizo", true),
	GCN(0x98E4, 0x98E4, "AMD Radeon R2-R5 (Stoney)", "Stoney", "gfx810", NMX_FAM_GFX8, "stoney", true),
	/* GCN 2, Sea Islands */
	GCN(0x6640, 0x665F, "AMD Radeon R7 260/260X, HD 7790 (Bonaire)", "Bonaire", "gfx704", NMX_FAM_GFX7, "bonaire",
	    false),
	GCN(0x67A0, 0x67BF, "AMD Radeon R9 290/290X/390/390X (Hawaii)", "Hawaii", "gfx701", NMX_FAM_GFX7, "hawaii", false),
	GCN(0x1304, 0x131D, "AMD Radeon R4-R7 (Kaveri)", "Kaveri", "gfx700", NMX_FAM_GFX7, "kaveri", true),
	GCN(0x9830, 0x983F, "AMD Radeon HD 8210-8400 (Kabini)", "Kabini", "gfx703", NMX_FAM_GFX7, "kabini", true),
	GCN(0x9850, 0x985F, "AMD Radeon R2-R3 (Mullins)", "Mullins", "gfx703", NMX_FAM_GFX7, "mullins", true),
	/* GCN 1, Southern Islands (Linux's amdgpu takes these with si_support=1; this port always builds that path) */
	GCN(0x6780, 0x679F, "AMD Radeon HD 7950/7970, R9 280/280X (Tahiti)", "Tahiti", "gfx600", NMX_FAM_GFX6, "tahiti",
	    false),
	GCN(0x6800, 0x681F, "AMD Radeon HD 7850/7870, R7 265/370, FirePro D300 (Pitcairn)", "Pitcairn", "gfx601",
	    NMX_FAM_GFX6, "pitcairn", false),
	GCN(0x6820, 0x683F, "AMD Radeon HD 7750/7770, R7 250X (Verde)", "Verde", "gfx601", NMX_FAM_GFX6, "verde", false),
	GCN(0x6600, 0x663F, "AMD Radeon R7 240/250, HD 8570 (Oland)", "Oland", "gfx602", NMX_FAM_GFX6, "oland", false),
	GCN(0x6660, 0x666F, "AMD Radeon R5 M230-M330 (Hainan)", "Hainan", "gfx602", NMX_FAM_GFX6, "hainan", false),
};

const struct nmx_amd_chip *nmx_amd_chip_lookup(uint16_t device, uint8_t rev)
{
	const size_t n = sizeof(chips) / sizeof(chips[0]);
	size_t i;

	for (i = 0; i < n; i++)
		if (chips[i].device == device && chips[i].device_last == device && chips[i].rev == rev)
			return &chips[i];
	for (i = 0; i < n; i++)
		if (chips[i].device == device && chips[i].device_last == device && chips[i].rev == 0xFF)
			return &chips[i];
	for (i = 0; i < n; i++)
		if (device >= chips[i].device && device <= chips[i].device_last && chips[i].rev == 0xFF)
			return &chips[i];
	return NULL;
}

bool nmx_amd_chip_for(uint16_t device, uint8_t rev, struct nmx_amd_chip *out)
{
	const struct nmx_amd_chip *row = nmx_amd_chip_lookup(device, rev);

	if (row == NULL)
		return false;
	*out = *row;
	out->device = out->device_last = device;
	out->rev = rev;     /* firmware choices depend on it (GC 11.0.0 rev 0xCE, the RDNA 4 kicker parts) */
	return true;
}

void nmx_amd_chip_apply_rev(struct nmx_amd_chip *c, uint32_t internal_rev)
{
	/* soc15_common_early_init: Raven-class with rev_id >= 0x8 sets AMD_APU_IS_RAVEN2, after discovery reported
	   the Raven versions; amdgpu_ucode_legacy_naming then picks raven2 for GC, PSP and SDMA (15DD and 15D8 alike) */
	if (c->family == NMX_FAM_GFX9_APU && IPV(c->gc) == IPN(9, 1, 0) && internal_rev >= 0x8) {
		c->gc = (struct nmx_ipver){ 9, 2, 2 };
		c->mp0 = c->mp1 = (struct nmx_ipver){ 10, 0, 1 };
		c->sdma = (struct nmx_ipver){ 4, 1, 1 };
		c->dcn = (struct nmx_ipver){ 1, 0, 1 };
	}
}

/* macOS 26.7.1, /System/Library/Extensions: every IOPCIMatch ID of Apple's AMD controllers and accelerators */
static const uint16_t apple_native_ids[] = {
	/* AMD9500Controller / AMDRadeonX4000: Polaris 10/11/20/21/30 (Ellesmere, Baffin) */
	0x67C0, 0x67C1, 0x67C2, 0x67C4, 0x67C7, 0x67C8, 0x67C9, 0x67CA, 0x67CC, 0x67CF, 0x67D0, 0x67DF,
	0x67E0, 0x67E1, 0x67E3, 0x67E7, 0x67E8, 0x67E9, 0x67EB, 0x67EF, 0x67FF,
	/* AMD10000Controller / AMDRadeonX5000: Vega 10, Vega 12, Vega 20 */
	0x6860, 0x6861, 0x6862, 0x6863, 0x6864, 0x6867, 0x6868, 0x6869, 0x686A, 0x686B, 0x686C, 0x686D, 0x686E,
	0x686F, 0x687F, 0x69A0, 0x69A1, 0x69A2, 0x69A3, 0x69AF, 0x66A0, 0x66A1, 0x66A2, 0x66A3, 0x66A7, 0x66AF,
	/* AMDRadeonX6000(Framebuffer): Navi 10, 12, 14, 21, 23 */
	0x7310, 0x7312, 0x7318, 0x7319, 0x731A, 0x731B, 0x731F, 0x7340, 0x7341, 0x7343, 0x7347, 0x734F,
	0x7360, 0x7362, 0x73A0, 0x73A2, 0x73A3, 0x73AB, 0x73AE, 0x73AF, 0x73BF, 0x73E0, 0x73E3, 0x73FF,
};

bool nmx_amd_apple_native(uint16_t device)
{
	size_t i;

	for (i = 0; i < sizeof(apple_native_ids) / sizeof(apple_native_ids[0]); i++)
		if (apple_native_ids[i] == device)
			return true;
	return false;
}

/* ---- what each family brings up ------------------------------------------------------------------------------- */
bool nmx_amd_has_psp(const struct nmx_amd_chip *c)
{
	return c->family >= NMX_FAM_GFX9_APU;
}

bool nmx_amd_has_mes(const struct nmx_amd_chip *c)
{
	return c->family >= NMX_FAM_GFX11;
}

/* swsmu (smu_cmn's mailbox, the wait the fork bounds): RDNA 2 on, and Renoir-class GC 9.3 (smu_v12_0) */
bool nmx_amd_swsmu(const struct nmx_amd_chip *c)
{
	return c->family >= NMX_FAM_GFX103 || (c->family == NMX_FAM_GFX9_APU && c->gc.minor == 3);
}

/* ---- firmware names, as amdgpu_ucode_ip_version_decode makes them ---------------------------------------------- */

/*
 * GC 9 APUs (amdgpu_ucode_legacy_naming): Raven2 is GC 9.2.2 (soc15 sets it from the chip's own revision), Picasso is
 * device 15D8, Renoir is device 1636 or 164C (AMD_APU_IS_RENOIR), every other GC 9.3 part is Green Sardine.
 */
static const char *gfx9_apu_name(const struct nmx_amd_chip *c)
{
	if (IPV(c->gc) == IPN(9, 2, 2))
		return "raven2";
	if (IPV(c->gc) == IPN(9, 1, 0))
		return c->device == 0x15D8 ? "picasso" : "raven";
	if (IPV(c->gc) == IPN(9, 3, 0))
		return (c->device == 0x1636 || c->device == 0x164C) ? "renoir" : "green_sardine";
	return NULL;
}

/* amdgpu_ucode_legacy_naming, the parts of it RDNA 2 reaches (GC 10.3, MP0/MP1 11.x and 13.0.1/3, SDMA 5.2) */
static const char *legacy_gc(struct nmx_ipver v)
{
	switch (IPV(v)) {
	case IPN(10, 3, 0): return "sienna_cichlid";
	case IPN(10, 3, 2): return "navy_flounder";
	case IPN(10, 3, 1): return "vangogh";
	case IPN(10, 3, 4): return "dimgrey_cavefish";
	case IPN(10, 3, 5): return "beige_goby";
	case IPN(10, 3, 3): return "yellow_carp";
	default: return NULL;
	}
}

static const char *legacy_mp0(struct nmx_ipver v)
{
	switch (IPV(v)) {
	case IPN(11, 0, 3): return "renoir";
	case IPN(11, 0, 7): return "sienna_cichlid";
	case IPN(11, 0, 11): return "navy_flounder";
	case IPN(11, 0, 12): return "dimgrey_cavefish";
	case IPN(11, 0, 13): return "beige_goby";
	case IPN(11, 5, 0): return "vangogh";
	case IPN(12, 0, 1): return "green_sardine";
	case IPN(13, 0, 1):
	case IPN(13, 0, 3): return "yellow_carp";
	default: return NULL;
	}
}

static const char *legacy_mp1(struct nmx_ipver v)
{
	switch (IPV(v)) {
	case IPN(11, 0, 7): return "sienna_cichlid_smc";
	case IPN(11, 0, 11): return "navy_flounder_smc";
	case IPN(11, 0, 12): return "dimgrey_cavefish_smc";
	case IPN(11, 0, 13): return "beige_goby_smc";
	default: return NULL;
	}
}

static const char *legacy_sdma(struct nmx_ipver v)
{
	switch (IPV(v)) {
	case IPN(5, 2, 0): return "sienna_cichlid_sdma";
	case IPN(5, 2, 2): return "navy_flounder_sdma";
	case IPN(5, 2, 4): return "dimgrey_cavefish_sdma";
	case IPN(5, 2, 5): return "beige_goby_sdma";
	case IPN(5, 2, 3): return "yellow_carp_sdma";
	case IPN(5, 2, 1): return "vangogh_sdma";
	default: return NULL;
	}
}

static void prefix(char *out, size_t n, const char *legacy, const char *ip, struct nmx_ipver v)
{
	if (legacy)
		snprintf(out, n, "%s", legacy);
	else
		snprintf(out, n, "%s_%u_%u_%u", ip, v.major, v.minor, v.rev);
}

/* one required file; alt (may be NULL) is one or more '|'-separated formats amdgpu accepts instead */
static void add(struct nmx_fw_list *l, const char *alt, const char *fmt, const char *pre)
{
	if (l->n >= NMX_FW_MAX)
		return;
	snprintf(l->name[l->n], NMX_FW_NAME, fmt, pre);
	l->alt[l->n][0] = 0;
	if (alt) {
		/* each '|'-separated piece is a format with one %s */
		const char *p = alt;
		size_t used = 0;

		while (*p && used < NMX_FW_ALT) {
			char piece[NMX_FW_NAME];
			size_t k = 0;

			while (p[k] && p[k] != '|' && k < sizeof(piece) - 1) {
				piece[k] = p[k];
				k++;
			}
			piece[k] = 0;
			used += (size_t)snprintf(l->alt[l->n] + used, NMX_FW_ALT - used, used ? "|" : "");
			if (used < NMX_FW_ALT)
				used += (size_t)snprintf(l->alt[l->n] + used, NMX_FW_ALT - used, piece, pre);
			p += k;
			if (*p == '|')
				p++;
		}
	}
	l->n++;
}

/* GCN 1-3: gfx_v6/v7/v8_0, gmc_v6/v7/v8_0, cik_sdma, sdma_v2_4/v3_0 init_microcode and si_dpm / amdgpu_cgs SMC */
static void gcn_firmware(const struct nmx_amd_chip *c, struct nmx_fw_list *l)
{
	const char *n = c->fw_name;
	const bool polaris = !strncmp(n, "polaris", 7);
	const bool dgpu = !c->apu;

	/* CP: Polaris tries <name>_*_2.bin first and falls back to the plain image */
	add(l, polaris ? "amdgpu/%s_pfp_2.bin" : NULL, "amdgpu/%s_pfp.bin", n);
	add(l, polaris ? "amdgpu/%s_me_2.bin" : NULL, "amdgpu/%s_me.bin", n);
	add(l, polaris ? "amdgpu/%s_ce_2.bin" : NULL, "amdgpu/%s_ce.bin", n);
	if (c->family >= NMX_FAM_GFX7)
		add(l, polaris ? "amdgpu/%s_mec_2.bin" : NULL, "amdgpu/%s_mec.bin", n);
	if (!strcmp(n, "kaveri"))
		add(l, NULL, "amdgpu/%s_mec2.bin", n);     /* gfx_v7_0: required on Kaveri only */
	add(l, NULL, "amdgpu/%s_rlc.bin", n);

	/* MC (memory controller) firmware: discrete SI/CIK, Topaz, Tonga and Polaris; never on APUs, Fiji or Vega M */
	if (c->family == NMX_FAM_GFX6)
		add(l, "amdgpu/si58_mc.bin", "amdgpu/%s_mc.bin", n);   /* gmc_v6_0: si58 by MC_SEQ_MISC0 */
	else if (dgpu && (c->family == NMX_FAM_GFX7 || !strcmp(n, "topaz") || !strcmp(n, "tonga")))
		add(l, NULL, "amdgpu/%s_mc.bin", n);
	else if (!strcmp(n, "polaris12"))
		add(l, "amdgpu/%s_k_mc.bin|amdgpu/polaris12_32_mc.bin", "amdgpu/%s_mc.bin", n);
	else if (polaris)
		add(l, "amdgpu/%s_k_mc.bin", "amdgpu/%s_mc.bin", n);

	/* SDMA: CIK and VI load one image per instance (two; Stoney has one); SI's DMA engine has no firmware */
	if (c->family >= NMX_FAM_GFX7) {
		add(l, NULL, "amdgpu/%s_sdma.bin", n);
		if (strcmp(n, "stoney"))
			add(l, NULL, "amdgpu/%s_sdma1.bin", n);
	}

	/* SMC: discrete parts only (APUs run their SMU from the platform firmware) */
	if (dgpu) {
		if (!strcmp(n, "hainan"))
			add(l, "amdgpu/%s_k_smc.bin|amdgpu/banks_k_2_smc.bin", "amdgpu/%s_smc.bin", n);
		else if (!strcmp(n, "polaris10") || !strcmp(n, "polaris11"))
			add(l, "amdgpu/%s_k_smc.bin|amdgpu/%s_k2_smc.bin|amdgpu/%s_smc_sk.bin", "amdgpu/%s_smc.bin", n);
		else if (!strcmp(n, "fiji") || !strcmp(n, "vegam") || !strcmp(n, "tahiti"))
			add(l, NULL, "amdgpu/%s_smc.bin", n);
		else
			add(l, "amdgpu/%s_k_smc.bin", "amdgpu/%s_smc.bin", n);
	}
}

int nmx_amd_firmware_for(const struct nmx_amd_chip *chip, bool with_display, struct nmx_fw_list *out)
{
	char gc[32], psp[32], smu[32], sdma[32];
	const uint32_t mp0 = chip ? IPV(chip->mp0) : 0;

	memset(out, 0, sizeof(*out));
	if (chip == NULL || chip->family == 0)
		return 0;
	if (chip->family <= NMX_FAM_GFX8) {
		if (chip->fw_name == NULL)
			return 0;
		gcn_firmware(chip, out);
		return out->n;      /* DCE has no firmware */
	}
	if (chip->family == NMX_FAM_GFX9_APU) {
		const char *a = gfx9_apu_name(chip);

		if (a == NULL)
			return 0;
		snprintf(gc, sizeof(gc), "%s", a);
		/* MP0 10.0.x carries the Raven-family name; MP0 12.0.1 is Green Sardine's (legacy naming) */
		prefix(psp, sizeof(psp), (chip->mp0.major == 10) ? a : legacy_mp0(chip->mp0), "psp", chip->mp0);
		snprintf(sdma, sizeof(sdma), "%s_sdma", a);
	} else {
		prefix(gc, sizeof(gc), legacy_gc(chip->gc), "gc", chip->gc);
		prefix(psp, sizeof(psp), legacy_mp0(chip->mp0), "psp", chip->mp0);
		prefix(sdma, sizeof(sdma), legacy_sdma(chip->sdma), "sdma", chip->sdma);
	}
	prefix(smu, sizeof(smu), legacy_mp1(chip->mp1), "smu", chip->mp1);

	/* GFX: gfx_v9_0 / gfx_v10_0 / gfx_v11_0 / gfx_v12_0 init_microcode, imu_v11/v12, amdgpu_mes_init_microcode */
	switch (chip->family) {
	case NMX_FAM_GFX9_APU:
		add(out, NULL, "amdgpu/%s_pfp.bin", gc);
		add(out, NULL, "amdgpu/%s_me.bin", gc);
		add(out, NULL, "amdgpu/%s_ce.bin", gc);
		/* gfx_v9_0: Picasso AM4 boards load rlc_am4, Raven kicker parts kicker_rlc (by revision) */
		add(out, "amdgpu/%s_rlc_am4.bin|amdgpu/%s_kicker_rlc.bin", "amdgpu/%s_rlc.bin", gc);
		add(out, NULL, "amdgpu/%s_mec.bin", gc);      /* mec2 is optional (gfx_v9_0 clears it) */
		break;
	case NMX_FAM_GFX103:
		/* mec2 is requested too, but a missing one is not an error (gfx_v10_0_init_microcode clears it) */
		add(out, NULL, "amdgpu/%s_pfp.bin", gc);
		add(out, NULL, "amdgpu/%s_me.bin", gc);
		add(out, NULL, "amdgpu/%s_ce.bin", gc);
		add(out, NULL, "amdgpu/%s_rlc.bin", gc);
		add(out, NULL, "amdgpu/%s_mec.bin", gc);
		break;
	case NMX_FAM_GFX11:
		add(out, NULL, "amdgpu/%s_pfp.bin", gc);
		add(out, NULL, "amdgpu/%s_me.bin", gc);
		/* gfx_v11_0_init_microcode: GC 11.0.0 revision 0xCE loads its own RLC image */
		if (IPV(chip->gc) == IPN(11, 0, 0) && chip->rev == 0xCE)
			add(out, NULL, "amdgpu/gc_11_0_0_rlc_1.bin%s", "");
		else
			add(out, NULL, "amdgpu/%s_rlc.bin", gc);
		add(out, NULL, "amdgpu/%s_mec.bin", gc);
		add(out, NULL, "amdgpu/%s_imu.bin", gc);
		/* scheduler pipe: _mes_2, falling back to _mes; KIQ pipe: _mes1 (not unified MES on GC 11) */
		add(out, "amdgpu/%s_mes.bin", "amdgpu/%s_mes_2.bin", gc);
		add(out, NULL, "amdgpu/%s_mes1.bin", gc);
		break;
	case NMX_FAM_GFX12:
		add(out, NULL, "amdgpu/%s_pfp.bin", gc);
		add(out, NULL, "amdgpu/%s_me.bin", gc);
		add(out, NULL, "amdgpu/%s_mec.bin", gc);
		add(out, NULL, "amdgpu/%s_rlc.bin", gc);
		/* the TOC is requested only for RLC backdoor autoload, never under PSP loading (gfx_v12_0_init_microcode) */
		add(out, NULL, "amdgpu/%s_imu.bin", gc);
		add(out, NULL, "amdgpu/%s_uni_mes.bin", gc);     /* amdgpu_uni_mes = 1 for GC 12 */
		break;
	default:
		break;
	}

	/* PSP: psp_v10_0 / psp_v12_0 (asd + ta), psp_v11_0 / psp_v13_0 / psp_v13_0_4 / psp_v14_0 init_microcode */
	if (chip->family == NMX_FAM_GFX9_APU) {
		add(out, NULL, "amdgpu/%s_asd.bin", psp);
		add(out, NULL, "amdgpu/%s_ta.bin", psp);
	} else {
		switch (mp0) {
		case IPN(11, 5, 0):
			add(out, NULL, "amdgpu/%s_asd.bin", psp);
			add(out, NULL, "amdgpu/%s_toc.bin", psp);
			break;
		case IPN(13, 0, 1): case IPN(13, 0, 3): case IPN(13, 0, 4): case IPN(13, 0, 5): case IPN(13, 0, 8):
		case IPN(13, 0, 11): case IPN(14, 0, 0): case IPN(14, 0, 1): case IPN(14, 0, 4):
			add(out, NULL, "amdgpu/%s_toc.bin", psp);
			add(out, NULL, "amdgpu/%s_ta.bin", psp);
			break;
		default:            /* 11.0.7/11/12/13, 13.0.0/7/10, 14.0.2/3: discrete parts load the sOS themselves */
			add(out, NULL, "amdgpu/%s_sos.bin", psp);
			add(out, NULL, "amdgpu/%s_ta.bin", psp);
			break;
		}
	}

	/* SMU firmware is the discrete parts' only: an APU's PMFW comes with the platform firmware */
	if (!chip->apu)
		add(out, NULL, "amdgpu/%s.bin", smu);
	add(out, NULL, "amdgpu/%s.bin", sdma);

	/* display firmware (amdgpu_dm.c): DMCU on DCN 1.0, DMCUB from DCN 2.1 on; by legacy name or DCN version */
	if (with_display) {
		char d[32];

		if (chip->family == NMX_FAM_GFX9_APU && chip->dcn.major == 1)
			add(out, NULL, "amdgpu/raven_dmcu.bin%s", "");
		else if (chip->family == NMX_FAM_GFX9_APU)
			add(out, NULL, "amdgpu/%s_dmcub.bin", gc);
		else if (legacy_gc(chip->gc))
			add(out, NULL, "amdgpu/%s_dmcub.bin", legacy_gc(chip->gc));
		else if (IPV(chip->dcn) == IPN(3, 5, 0))
			add(out, NULL, "amdgpu/dcn_3_5_dmcub.bin%s", "");
		else {
			snprintf(d, sizeof(d), "%u_%u_%u", chip->dcn.major, chip->dcn.minor, chip->dcn.rev);
			add(out, NULL, "amdgpu/dcn_%s_dmcub.bin", d);
		}
	}
	return out->n;
}

/* the file, or any '|'-separated alternative to it, is installed */
static bool fw_present(struct nmx_safe_ctx *c, const char *name, const char *alts)
{
	char one[NMX_FW_NAME];
	size_t k;

	if (c->hal.fw_exists == NULL)
		return false;
	if (c->hal.fw_exists(c->hal.cookie, name))
		return true;
	while (alts && *alts) {
		for (k = 0; alts[k] && alts[k] != '|' && k < sizeof(one) - 1; k++)
			one[k] = alts[k];
		one[k] = 0;
		if (k && c->hal.fw_exists(c->hal.cookie, one))
			return true;
		alts += k;
		if (*alts == '|')
			alts++;
	}
	return false;
}

enum nmx_safe_res nmx_safe_check_firmware(struct nmx_safe_ctx *c, const struct nmx_amd_chip *chip)
{
	struct nmx_fw_list *const l = &c->fw;      /* in the ctx, not on the stack */
	char extra[160];
	int n, i;

#ifdef NMX_SAFE_OLD
	(void)chip; (void)l; (void)extra; (void)n; (void)i; (void)fw_present;
	c->done_mask |= B(NMX_ST_FIRMWARE);
	return NMX_SAFE_OK;     /* upstream: firmware is requested block by block, nothing checks the set first */
#else
	if (nmx_safe_stage_begin(c, NMX_ST_FIRMWARE, "check") != NMX_SAFE_OK)
		return NMX_SAFE_EABORT;
	/* the registry device-id is what Apple's IOPCIMatch sees: a spoofed card (WhateverGreen, OpenCore) is Apple's */
	if (chip != NULL && (nmx_amd_apple_native(chip->device) ||
			     (c->policy.registry_device && nmx_amd_apple_native(c->policy.registry_device))) &&
	    !c->policy.allow_native) {
		fail(c, NMX_ST_FIRMWARE, "chip", NMX_SAFE_EREFUSED, "chip=apple-native");
		c->stage = NMX_ST_NONE;
		return NMX_SAFE_EREFUSED;
	}
	if (chip == NULL || !chip->supported) {
		snprintf(extra, sizeof(extra), "chip=%s", chip ? chip->why_not : "unknown");
		fail(c, NMX_ST_FIRMWARE, "chip", NMX_SAFE_EREFUSED, extra);
		c->stage = NMX_ST_NONE;
		return NMX_SAFE_EREFUSED;
	}
	n = nmx_amd_firmware_for(chip, c->policy.level >= 3, l);
	if (n == 0) {
		fail(c, NMX_ST_FIRMWARE, "table", NMX_SAFE_EREFUSED, "no-firmware-table");
		c->stage = NMX_ST_NONE;
		return NMX_SAFE_EREFUSED;
	}
	for (i = 0; i < n; i++) {
		if (!fw_present(c, l->name[i], l->alt[i][0] ? l->alt[i] : NULL)) {
			snprintf(extra, sizeof(extra), "missing=%s", l->name[i]);
			fail(c, NMX_ST_FIRMWARE, "check", NMX_SAFE_ENOFW, extra);
			c->stage = NMX_ST_NONE;
			return NMX_SAFE_ENOFW;
		}
	}
	return nmx_safe_stage_end(c, NMX_SAFE_OK);
#endif
}
