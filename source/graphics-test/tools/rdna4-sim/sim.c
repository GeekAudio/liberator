/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * The simulated RDNA 4 GPU and the attach replayed against it. See sim.h.
 *
 * The replay (sim_attach) follows amdgpu's control flow and the mailbox sequences of psp_v14_0.c
 * (psp_v14_0_bootloader_load_component, _load_sos, _ring_create, psp_v14_0_wait_for_bootloader) and smu_cmn.c
 * (smu_cmn_send_smc_msg_with_param, __smu_cmn_reg2errno), Linux amdgpu, Copyright Advanced Micro Devices, Inc.,
 * MIT licence. It is a model of those sequences for testing, not a copy of their code.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "sim.h"

#ifndef EREMOTEIO
#define EREMOTEIO 121     /* Linux only; smu_cmn returns it for an unrecognised response */
#endif

#define ALL_ONES      0xFFFFFFFFu
#define SOS_SIGN      0x0E2F0050u     /* any nonzero value: psp_v14_0_is_sos_alive tests nonzero */
#define WATCH_US      500000u         /* the kext watchdog's period (NMX_SAFE_WATCH_MS) */

void sim_init(struct sim *s, enum sim_fault f)
{
	memset(s, 0, sizeof(*s));
	s->fault = f;
	s->read_limit = 200000000ull;
	s->time_limit_us = 900000000ull;    /* 15 virtual minutes: far past every budget; reaching it is a hang */
	s->c2p35 = f == F_BL_NEVER_READY ? 0 : 0x80000000u;
	s->c2p81 = f == F_PROVISIONED ? SOS_SIGN : 0;
	s->smu_resp = 1;                    /* the previous message (from the firmware's own boot) finished */
	s->fb_base = f == F_UNPOSTED ? 0 : 0x00008000u;
	s->fb_top = f == F_UNPOSTED ? 0 : 0x000083FFu;
	s->memsize = f == F_UNPOSTED ? 0 : 8192;
	s->smc_running = f == F_PROVISIONED;
	s->dead = f == F_DEAD_AT_START;
	s->next_watch_us = WATCH_US;
	s->bus_master = true;
}

void sim_schedule_write(struct sim *s, uint32_t reg, uint32_t val, uint64_t us)
{
	s->sched_reg = reg;
	s->sched_val = val;
	s->sched_at = s->t_us + us;
}

static void hang_check(struct sim *s)
{
	if (s->reads > s->read_limit || s->t_us > s->time_limit_us) {
		s->hung = true;
		longjmp(s->hang, 1);
	}
}

static void events(struct sim *s)
{
	int i;

	if (s->sched_at && s->t_us >= s->sched_at) {
		if (s->sched_reg == SIM_C2P(35))
			s->c2p35 = s->sched_val;
		s->sched_at = 0;
	}
	if (s->bl_ready_at && s->t_us >= s->bl_ready_at) {
		s->c2p35 |= 0x80000000u;    /* command done, status 0 */
		s->bl_ready_at = 0;
	}
	if (s->sos_at && s->t_us >= s->sos_at) {
		s->c2p81 = SOS_SIGN;
		s->c2p35 = 0x80000000u;
		s->sos_at = 0;
	}
	if (s->ring_at && s->t_us >= s->ring_at) {
		s->c2p64 = 0x80000000u | (s->fault == F_RING_NAK ? 0x0004u : 0);
		s->ring_at = 0;
	}
	if (s->smu_at && s->t_us >= s->smu_at) {
		s->smu_resp = s->fault == F_SMU_FAIL ? 0xFFu : 0x1u;
		s->smu_at = 0;
	}
	for (i = 0; i < 4; i++)
		if (s->fence_at[i] && s->t_us >= s->fence_at[i]) {
			s->fence[i] = s->fence_pending[i];
			s->fence_at[i] = 0;
		}
}

/* the kext's watchdog fires on its own thread every 500 ms; here, whenever virtual time crosses a boundary */
static void watch(struct sim *s)
{
	while (s->watch_ctx && s->t_us >= s->next_watch_us) {
		s->next_watch_us += WATCH_US;
		nmx_safe_tick(s->watch_ctx);
	}
}

static void advance(struct sim *s, uint64_t us)
{
	s->t_us += us;
	hang_check(s);
	watch(s);
	events(s);
}

uint32_t sim_rreg(struct sim *s, uint32_t reg)
{
	s->reads++;
	advance(s, 1);
	if (s->dead)
		return ALL_ONES;
	switch (reg) {
	case SIM_C2P(35): return s->c2p35;
	case SIM_C2P(36): return s->c2p36;
	case SIM_C2P(64): return s->c2p64;
	case SIM_C2P(69): return s->c2p69;
	case SIM_C2P(70): return s->c2p70;
	case SIM_C2P(71): return s->c2p71;
	case SIM_C2P(81): return s->c2p81;
	case SIM_SMU_RESP: return s->fault == F_SMU_ALL_ONES ? ALL_ONES : s->smu_resp;
	case SIM_SMU_ARG: return s->smu_arg;
	case SIM_SMU_MSG: return s->smu_msg;
	case SIM_FB_BASE: return s->fb_base;
	case SIM_FB_TOP: return s->fb_top;
	case SIM_MEMSIZE: return s->memsize;
	case SIM_FENCE_PSP: return s->fence[0];
	case SIM_FENCE_GFX: return s->fence[1];
	case SIM_FENCE_SDMA: return s->fence[2];
	case SIM_FENCE_MES: return s->fence[3];
	default: return 0;
	}
}

void sim_delay(struct sim *s, uint32_t us)
{
	advance(s, us);
}

static void fence_submit(struct sim *s, int i, uint32_t v)
{
	s->fence_pending[i] = v;
	if (i == 1 && s->fault == F_GFX_FENCE_STUCK)
		return;
	s->fence_at[i] = s->t_us + 100;
}

void sim_wreg(struct sim *s, uint32_t reg, uint32_t val)
{
	s->writes++;
	advance(s, 1);
	if (reg >= SIM_DCN_LO && reg <= SIM_DCN_HI)
		s->display_writes++;
	if (s->dead)
		return;
	switch (reg) {
	case SIM_C2P(35):
		s->bl_cmds++;
		if (s->fault == F_DEAD_IN_PSP) {
			s->dead = true;
			return;
		}
		s->c2p35 = val & 0x7FFFFFFFu;   /* busy until the bootloader finishes */
		if (val == BL_LOAD_SOSDRV) {
			s->sos_loads++;
			if (s->fault != F_SOS_NEVER_ALIVE)
				/*
				 * mac-amdgpu measured sign of life 8 ms AFTER the driver's 20 ms handshake delay, so about
				 * 28 ms after this write. The timing matters: psp_v14_0_bootloader_load_sos reads its
				 * C2PMSG_81 baseline after mdelay(20) and then waits for a change, so an sOS that signed
				 * life inside the delay would never be seen to change (amdgpu would time out on it).
				 */
				s->sos_at = s->t_us + 28000;
		} else if (s->fault != F_BL_NEVER_READY) {
			s->bl_ready_at = s->t_us + 200;
		}
		return;
	case SIM_C2P(36): s->c2p36 = val; return;
	case SIM_C2P(64):
		if (s->fault == F_DEAD_IN_PSP) {
			s->dead = true;
			return;
		}
		s->c2p64 = val;
		if (val == GFX_CTRL_CMD_ID_INIT_GPCOM_RING)
			s->ring_at = s->t_us + 300;
		return;
	case SIM_C2P(69): s->c2p69 = val; return;
	case SIM_C2P(70): s->c2p70 = val; return;
	case SIM_C2P(71): s->c2p71 = val; return;
	case SIM_SMU_RESP: s->smu_resp = val; return;
	case SIM_SMU_ARG: s->smu_arg = val; return;
	case SIM_SMU_MSG:
		s->smu_msgs++;
		s->smu_msg = val;
		if (s->fault != F_SMU_SILENT)
			s->smu_at = s->t_us + 50;
		return;
	case SIM_FENCE_PSP: fence_submit(s, 0, val); return;
	case SIM_FENCE_GFX: fence_submit(s, 1, val); return;
	case SIM_FENCE_SDMA: fence_submit(s, 2, val); return;
	case SIM_FENCE_MES: fence_submit(s, 3, val); return;
	default: return;
	}
}

void sim_set_apu(struct sim *s)
{
	s->c2p81 = SOS_SIGN;
}

/* a GFX-only mode 2 reset (Renoir-class): the display engine, the PSP and the SMU keep running */
static void sim_mode2_reset(struct sim *s)
{
	s->mode2_resets++;
}

void sim_mode1_reset(struct sim *s)
{
	/* a mode 1 reset resets every IP, the display engine with them: the firmware's screen goes dark */
	s->mode1_resets++;
	s->screen_blanked = true;
	s->display_writes++;
	s->c2p81 = 0;
	s->c2p35 = 0x80000000u;
	s->smc_running = false;
}

struct nmx_safe_regs sim_regs(void)
{
	struct nmx_safe_regs r = { SIM_C2P(35), SIM_C2P(81), SIM_FB_BASE, SIM_FB_TOP, SIM_MEMSIZE };
	return r;
}

/* ---- the hooks ---------------------------------------------------------------------------------------------------- */
static uint32_t h_rreg(void *k, uint32_t dw) { return sim_rreg(k, dw); }
static void h_delay(void *k, uint32_t us) { sim_delay(k, us); }
static uint64_t h_now(void *k)
{
	struct sim *s = k;
	return s->fault == F_CLOCK_STUCK ? s->t_frozen : s->t_us;
}
static void h_record(void *k, const char *line)
{
	struct sim *s = k;
	snprintf(s->line, sizeof(s->line), "%s", line);
	s->lines++;
}
/* the glue's halt: bus mastering off (and no further register access) */
static void h_halt(void *k)
{
	struct sim *s = k;
	s->bus_master = false;
}

/* amdgpu_fence_driver_force_completion on every ring: each fence reads as its latest submitted value */
static void h_abort(void *k)
{
	struct sim *s = k;
	int i;

	if (s->bus_master)
		s->released_while_dma = true;   /* the init thread may now free what a running engine still writes */
	s->fence_released = true;
	for (i = 0; i < 4; i++) {
		s->fence[i] = s->fence_pending[i];
		s->fence_at[i] = 0;
	}
}
static bool h_fw(void *k, const char *name)
{
	struct sim *s = k;
	return !(s->fault == F_MISSING_FW && s->missing_fw && strcmp(s->missing_fw, name) == 0);
}

struct nmx_safe_hal sim_hal(struct sim *s)
{
	struct nmx_safe_hal h = { s, h_rreg, h_now, h_delay, h_record, h_halt, h_abort, h_fw };
	return h;
}

/* ---- the attach, replayed ---------------------------------------------------------------------------------------- */
struct run { struct sim *s; struct nmx_safe_ctx *c; uint32_t to; const struct nmx_amd_chip *chip; };

/* the forked psp_wait_for */
static int psp_wait_for(struct run *r, uint32_t reg, uint32_t val, uint32_t mask, bool changed)
{
	return nmx_safe_errno(nmx_safe_poll(r->c, reg, val, mask, changed, r->to, NULL));
}

static int wait_for_bootloader(struct run *r)
{
	int ret = 0, i;

	for (i = 0; i < 10; i++) {          /* psp_v14_0_wait_for_bootloader: ten tries */
		ret = psp_wait_for(r, SIM_C2P(35), 0x80000000u, 0x80000000u, false);
		if (ret == 0)
			return 0;
	}
	return ret;
}

static int load_component(struct run *r, uint32_t cmd)
{
	int ret;

	if (sim_rreg(r->s, SIM_C2P(81)) != 0)   /* psp_v14_0_is_sos_alive */
		return 0;
	ret = wait_for_bootloader(r);
	if (ret)
		return ret;
	sim_wreg(r->s, SIM_C2P(36), 0x00080000u);        /* fw_pri MC address >> 20 */
	sim_wreg(r->s, SIM_C2P(35), cmd);
	return wait_for_bootloader(r);
}

static int load_sos(struct run *r)
{
	int ret;

	if (sim_rreg(r->s, SIM_C2P(81)) != 0)
		return 0;
	ret = wait_for_bootloader(r);
	if (ret)
		return ret;
	sim_wreg(r->s, SIM_C2P(36), 0x00080000u);
	sim_wreg(r->s, SIM_C2P(35), BL_LOAD_SOSDRV);
	sim_delay(r->s, 20000);                  /* "there might be handshake issue with hardware which needs delay" */
	return psp_wait_for(r, SIM_C2P(81), sim_rreg(r->s, SIM_C2P(81)), 0, true);
}

static int ring_create(struct run *r)
{
	sim_wreg(r->s, SIM_C2P(69), 0x1000u);
	sim_wreg(r->s, SIM_C2P(70), 0);
	sim_wreg(r->s, SIM_C2P(71), 0x1000u);
	sim_wreg(r->s, SIM_C2P(64), GFX_CTRL_CMD_ID_INIT_GPCOM_RING);
	sim_delay(r->s, 20000);
	return psp_wait_for(r, SIM_C2P(64), 0x80000000u, 0x8000FFFFu, false);
}

/*
 * The bootloader components each PSP generation loads before the sOS, in psp_hw_start's order (psp_v11_0,
 * psp_v13_0 and psp_v14_0 bootloader_load_* callbacks). Which ones a card's sOS package carries varies; the model
 * loads every one its generation can. An APU loads none: its sOS is already alive, and each load returns at once.
 */
static const uint32_t chain_v11[] = { BL_LOAD_KDB, BL_LOAD_SPL, BL_LOAD_SYSDRV };
static const uint32_t chain_v13[] = { BL_LOAD_KDB, BL_LOAD_SPL, BL_LOAD_SYSDRV, BL_LOAD_SOCDRV, BL_LOAD_INTFDRV,
				      BL_LOAD_DBGDRV, BL_LOAD_RASDRV };
static const uint32_t chain_v14[] = { BL_LOAD_KDB, BL_LOAD_SPL, BL_LOAD_SYSDRV, BL_LOAD_SOCDRV, BL_LOAD_INTFDRV,
				      BL_LOAD_HADDRV, BL_LOAD_RASDRV, BL_LOAD_IPKEYMGRDRV };

unsigned sim_chain_len(const struct nmx_amd_chip *chip)
{
	if (!nmx_amd_has_psp(chip) || chip->apu)
		return 0;   /* no PSP, or an APU whose sOS the platform started */
	return chip->mp0.major == 11 ? 3 : chip->mp0.major == 13 ? 7 : 8;
}

static int psp_hw_init(struct run *r)
{
	const uint32_t *chain = r->chip->mp0.major == 11 ? chain_v11 : r->chip->mp0.major == 13 ? chain_v13 : chain_v14;
	const unsigned n = sim_chain_len(r->chip);
	unsigned i;
	int ret;

	for (i = 0; i < n; i++) {
		ret = load_component(r, chain[i]);
		if (ret)
			return ret;
	}
	ret = load_sos(r);
	if (ret)
		return ret;
	ret = ring_create(r);
	if (ret)
		return ret;
	/* one GPCOM command per firmware image (LOAD_IP_FW), each answered through the PSP fence */
	for (i = 1; i <= 10; i++) {
		sim_wreg(r->s, SIM_FENCE_PSP, i);
		ret = psp_wait_for(r, SIM_FENCE_PSP, i, ALL_ONES, false);
		if (ret)
			return ret;
	}
	return 0;
}

/* smu_cmn_send_smc_msg_with_param and __smu_cmn_reg2errno */
static int smu_reg2errno(uint32_t reg)
{
	switch (reg) {
	case 0x00: return -ETIME;           /* SMU_RESP_NONE */
	case 0x01: return 0;                /* SMU_RESP_OK */
	case 0xFF: return -EIO;             /* SMU_RESP_CMD_FAIL */
	case 0xFE: return -EOPNOTSUPP;      /* SMU_RESP_CMD_UNKNOWN */
	case 0xFD: return -EIO;             /* SMU_RESP_CMD_BAD_PREREQ */
	case 0xFC: return -EBUSY;           /* SMU_RESP_BUSY_OTHER */
	default: return -EREMOTEIO;
	}
}

/*
 * The SMU waits of the families that do not go through smu_cmn (SI's si_send_msg_to_smc, powerplay's smu7/smu8/smu10
 * phm_wait_for_register_unequal): usec_timeout iterations of read and udelay(1), unchanged by the port. Safe attach
 * covers these families through the stage budget, the watchdog and the record, not through this wait.
 */
static uint32_t legacy_smu_wait(struct run *r)
{
	uint32_t i, v = 0;

	for (i = 0; i < r->to; i++) {
		v = sim_rreg(r->s, SIM_SMU_RESP);
		if (v != 0)
			return v;
		sim_delay(r->s, 1);
	}
	return 0;
}

static uint32_t smu_wait(struct run *r)
{
	return nmx_amd_swsmu(r->chip) ? nmx_safe_poll_nonzero(r->c, SIM_SMU_RESP, r->to * 20) : legacy_smu_wait(r);
}

static int smu_send(struct run *r, uint32_t msg, uint32_t param)
{
	uint32_t reg = smu_wait(r);
	int res = smu_reg2errno(reg);

	if (res == -EREMOTEIO || res == -ETIME)
		return res;
	sim_wreg(r->s, SIM_SMU_RESP, 0);
	sim_wreg(r->s, SIM_SMU_ARG, param);
	sim_wreg(r->s, SIM_SMU_MSG, msg);
	reg = smu_wait(r);
	return smu_reg2errno(reg);
}

static int smu_hw_init(struct run *r)
{
	int ret = smu_send(r, 0x1 /* TestMessage */, 0x1234);

	if (ret)
		return ret;
	return smu_send(r, 0x2 /* GetSmuVersion */, 0);
}

/* a ring test bounded the way amdgpu's are (usec_timeout) */
static int ring_test(struct run *r, uint32_t reg)
{
	sim_wreg(r->s, reg, 1);
	return psp_wait_for(r, reg, 1, ALL_ONES, false);
}

/*
 * The GFX block's first wait is a fence wait with no timeout of its own (as a dma_fence_wait in a buffer clear):
 * only a signal ends it. The kext's watchdog and amdgpu's force completion are what can provide that signal.
 */
static int gfx_hw_init(struct run *r)
{
	sim_wreg(r->s, SIM_FENCE_GFX, 1);
	while (r->s->fence[1] != 1)
		sim_delay(r->s, 1000);
	return 0;
}

static enum nmx_safe_res res_of(struct nmx_safe_ctx *c, int r)
{
	if (r == 0)
		return NMX_SAFE_OK;
	if (c->aborted && c->last_res != NMX_SAFE_OK)
		return c->last_res;
	if (r == -ETIME || r == -ETIMEDOUT)
		return NMX_SAFE_ETIME;
	if (r == -ENODEV)
		return NMX_SAFE_EDEAD;
	if (r == -EIO && c->last_res == NMX_SAFE_ENAK)
		return NMX_SAFE_ENAK;
	if (r == -ENOENT)
		return NMX_SAFE_ENOFW;
	return NMX_SAFE_EFAIL;
}

/* the hw_init wrapper (nmx_amdgpu_safe_glue.c w_hw_init) around one block */
static int hw(struct run *r, enum nmx_stage st, int (*body)(struct run *))
{
	enum nmx_safe_res g = nmx_safe_stage_begin(r->c, st, "hw_init");
	int ret;

	if (g != NMX_SAFE_OK)
		return nmx_safe_errno(g);
	r->s->stages_started[st]++;
	ret = body(r);
	g = nmx_safe_stage_end(r->c, res_of(r->c, ret));
	if (ret == 0 && g != NMX_SAFE_OK)
		ret = nmx_safe_errno(g);
	return ret;
}

static int common_hw_init(struct run *r) { sim_wreg(r->s, SIM_HDP, 1); return 0; }
static int gmc_hw_init(struct run *r) { sim_wreg(r->s, SIM_HDP + 1, 1); return 0; }
static int ih_hw_init(struct run *r) { sim_wreg(r->s, SIM_HDP + 2, 1); return 0; }
static int sdma_hw_init(struct run *r) { return ring_test(r, SIM_FENCE_SDMA); }
static int mes_hw_init(struct run *r) { return ring_test(r, SIM_FENCE_MES); }
static int media_hw_init(struct run *r) { r->s->optional_runs++; sim_wreg(r->s, SIM_HDP + 3, 1); return 0; }
static int display_hw_init(struct run *r) { sim_wreg(r->s, SIM_DCN_LO, 1); return 0; }
static int late_init(struct run *r) { (void)r; return 0; }

int sim_attach(struct sim *s, struct nmx_safe_ctx *c, const struct nmx_amd_chip *chip, int usec_timeout)
{
	struct run r = { s, c, (uint32_t)usec_timeout, chip };
	struct nmx_safe_regs regs = sim_regs();
	struct nmx_fw_list l;
	int n, i, ret;

	s->watch_ctx = c;

	/* amdgpu_device_ip_early_init, after discovery: the safe-attach entry point */
	nmx_safe_preflight(c, &regs, usec_timeout);
	if (c->failed)
		return nmx_safe_errno(c->fail_res);
	if (nmx_safe_check_firmware(c, chip) != NMX_SAFE_OK)
		return nmx_safe_errno(c->fail_res);
	/* each block's early_init requests its firmware (gfx_v12_0_init_microcode and the rest) */
	n = nmx_amd_firmware_for(chip, false, &l);
	for (i = 0; i < n; i++)
		if (!sim_hal(s).fw_exists(s, l.name[i]) && !(l.alt[i][0] && sim_hal(s).fw_exists(s, l.alt[i]))) {
			nmx_safe_note_fail(c, NMX_ST_FIRMWARE, "early_init", NMX_SAFE_ENOFW);
			return -ENOENT;
		}

	/* amdgpu_device_init: soc24/soc21/nv need_reset_on_init read the sOS sign of life (never on an APU) */
	/*
	 * need_reset_on_init: Renoir-class APUs always (soc15: "CP hangs in IGT reloading test on RN, reset to WA"),
	 * with a GFX-only mode 2 (soc15_asic_reset_method on MP1 12.0.x); other APUs never; SI/CIK/VI when the SMC
	 * runs (cik/vi), by PCI/legacy or BACO; later discrete parts when the sOS is alive, by mode 1.
	 */
	{
		const bool renoir = chip->family == NMX_FAM_GFX9_APU && chip->gc.minor == 3;
		const bool need = renoir || (!chip->apu && (c->has_psp ? sim_rreg(s, SIM_C2P(81)) != 0 : s->smc_running));
		const enum nmx_reset_method m = renoir ? NMX_RESET_MODE2 : c->has_psp ? NMX_RESET_MODE1 :
						chip->family == NMX_FAM_GFX8 ? NMX_RESET_BACO : NMX_RESET_PCI;

		if (need) {
			ret = nmx_safe_errno(nmx_safe_reset_gate(c, m));
			if (ret)
				return ret;
			if (m == NMX_RESET_MODE2)
				sim_mode2_reset(s);
			else
				sim_mode1_reset(s);
			if (c->stage == NMX_ST_RESET_GATE)
				nmx_safe_stage_end(c, NMX_SAFE_OK);
		}
	}

	/* amdgpu_device_ip_init: common and GMC in the sw pass, IH in phase 1, PSP in fw_loading, the rest in phase 2 */
	if ((ret = hw(&r, NMX_ST_COMMON, common_hw_init)) ||
	    (ret = hw(&r, NMX_ST_GMC, gmc_hw_init)) ||
	    (ret = hw(&r, NMX_ST_IH, ih_hw_init)) ||
	    (c->has_psp && (ret = hw(&r, NMX_ST_PSP, psp_hw_init))) ||
	    (ret = hw(&r, NMX_ST_SMU, smu_hw_init)))
		return ret;
	if (nmx_safe_block_enabled(c, NMX_BLK_DISPLAY) && (ret = hw(&r, NMX_ST_DISPLAY, display_hw_init)))
		return ret;
	if ((ret = hw(&r, NMX_ST_GFX, gfx_hw_init)) || (ret = hw(&r, NMX_ST_SDMA, sdma_hw_init)))
		return ret;
	if (nmx_safe_block_enabled(c, NMX_BLK_MEDIA) && (ret = hw(&r, NMX_ST_OPTIONAL, media_hw_init)))
		return ret;
	/* GC 10.3 has no MES block: its compute queues go through the KIQ on GFX */
	if (c->has_mes && (ret = hw(&r, NMX_ST_MES, mes_hw_init)))
		return ret;
	if ((ret = hw(&r, NMX_ST_LATE, late_init)))
		return ret;
	s->watch_ctx = NULL;
	return 0;
}
