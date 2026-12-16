/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Safe attach, proven offline against the simulated AMD GPU (sim.c): GCN 1-3, the Vega APUs, RDNA 2, 3, 3.5 and 4,
 * discrete and APU.
 *
 * Every arm is a sentence that states what must be true. Each arm also says whether the upstream build must FAIL it:
 * built with -DNMX_SAFE_OLD, the core waits, decides the reset and runs the ladder the way upstream amdgpu does, and
 * an arm marked "guard" must fail there, which proves that guard is what makes it pass. Arms marked "both" are
 * positive controls (a healthy card comes up, amdgpu's own behaviour is kept) and must pass in both builds.
 *
 * The family arms run once per card in fams[]: one discrete card per die and one per APU generation.
 *
 * Build and run: see run.sh. Exit status 0 only when every arm meets its expectation for the build it is in.
 */
#include <stdio.h>
#include <string.h>
#include "sim.h"

#ifdef NMX_SAFE_OLD
static const int old_build = 1;
#else
static const int old_build = 0;
#endif

#define USEC_TIMEOUT 100000     /* AMDGPU_MAX_USEC_TIMEOUT, amdgpu's usec_timeout default */

struct fam { const char *tag; uint16_t dev; uint8_t rev; };

/* one card per die / APU generation; the RDNA 2 discrete IDs are ones Apple's driver does NOT match */
static const struct fam fams[] = {
	{ "Navi 48 (RX 9070 XT, gfx1201)", 0x7550, 0xC0 },
	{ "Navi 44 (RX 9060 XT, gfx1200)", 0x7590, 0xC0 },
	{ "Navi 31 (RX 7900 XTX, gfx1100)", 0x744C, 0xC8 },
	{ "Navi 32 (RX 7800 XT, gfx1101)", 0x747E, 0xC8 },
	{ "Navi 33 (RX 7600, gfx1102)", 0x7480, 0xCF },
	{ "Phoenix APU (780M, gfx1103)", 0x15BF, 0xC1 },
	{ "Strix Point APU (890M, gfx1150)", 0x150E, 0xD1 },
	{ "Strix Halo APU (8060S, gfx1151)", 0x1586, 0xC1 },
	{ "Krackan Point APU (860M, gfx1152)", 0x1114, 0xC2 },
	{ "Phoenix refresh APU (780M, gfx1103)", 0x1900, 0x01 },
	{ "Polaris 20 (RX 590 GME, gfx803, not Apple-native)", 0x6FDF, 0xC0 },
	{ "Navi 21 (RX 6950 XT, gfx1030)", 0x73A5, 0xC0 },
	{ "Navi 22 (RX 6700 XT, gfx1031)", 0x73DF, 0xC1 },
	{ "Navi 23 (RX 6650 XT, gfx1032)", 0x73EF, 0xC1 },
	{ "Navi 24 (RX 6500 XT, gfx1034)", 0x743F, 0xC1 },
	{ "Rembrandt APU (680M, gfx1035)", 0x1681, 0xC1 },
	{ "Raphael APU (gfx1036)", 0x164E, 0xC1 },
	{ "Raven APU (Vega 11, gfx902)", 0x15DD, 0xC1 },
	{ "Picasso APU (Vega 11, gfx902)", 0x15D8, 0xC1 },
	{ "Renoir APU (gfx90c)", 0x1636, 0xC1 },
	{ "Cezanne APU (gfx90c)", 0x1638, 0xC1 },
	{ "Polaris 12 (RX 550, gfx803, not Apple-native)", 0x699F, 0xC7 },
	{ "Vega M (Polaris 22, gfx803)", 0x694C, 0xC0 },
	{ "Fiji (R9 Fury X, gfx803)", 0x7300, 0xC8 },
	{ "Tonga (R9 380, gfx802)", 0x6939, 0xF1 },
	{ "Carrizo APU (gfx801)", 0x9874, 0xC4 },
	{ "Stoney APU (gfx810)", 0x98E4, 0xC8 },
	{ "Hawaii (R9 290X, gfx701)", 0x67B0, 0x00 },
	{ "Bonaire (R7 260X, gfx704)", 0x6658, 0x00 },
	{ "Kaveri APU (gfx700)", 0x1304, 0x00 },
	{ "Tahiti (HD 7970, gfx600)", 0x6798, 0x00 },
	{ "Pitcairn (HD 7870, gfx601)", 0x6818, 0x00 },
	{ "Oland (R7 240, gfx602)", 0x6611, 0x00 },
};

struct out {
	struct sim s;
	struct nmx_safe_ctx c;
	struct nmx_amd_chip chip;
	bool known;
	int ret;
	bool hung;
};

static struct out o;    /* one run at a time; large (holds a jmp_buf and the line) */
static char why[256];

/* the ctx as nmx_amdgpu_safe_early sets it: family flags from the chip, the policy from the kext */
static void setup(struct out *r, enum sim_fault f, uint16_t dev, uint8_t rev, enum nmx_console con, int level,
		  const char *missing)
{
	struct nmx_safe_hal hal;
	struct nmx_safe_policy pol = { con, level, true, level >= 3, false, 0 };

	sim_init(&r->s, f);
	r->s.missing_fw = missing;
	r->known = nmx_amd_chip_for(dev, rev, &r->chip);
	if (r->known && r->chip.apu)
		sim_set_apu(&r->s);
	hal = sim_hal(&r->s);
	nmx_safe_init(&r->c, &hal, &pol);
	r->c.has_mes = !r->known || nmx_amd_has_mes(&r->chip);
	r->c.has_psp = !r->known || nmx_amd_has_psp(&r->chip);
	r->c.apu = r->known && r->chip.apu;
	r->ret = 0;
	r->hung = false;
}

static void attach(struct out *r, enum sim_fault f, uint16_t dev, uint8_t rev, enum nmx_console con, int level,
		   const char *missing)
{
	setup(r, f, dev, rev, con, level, missing);
	if (setjmp(r->s.hang)) {
		r->hung = true;
		r->ret = -1;
		return;
	}
	r->ret = sim_attach(&r->s, &r->c, r->known ? &r->chip : NULL, USEC_TIMEOUT);
}

static bool has(const char *hay, const char *needle) { return strstr(hay, needle) != NULL; }

static uint32_t ladder_mask(bool has_mes, bool has_psp)
{
	uint32_t m = 0;
	int st[] = { NMX_ST_PREFLIGHT, NMX_ST_FIRMWARE, NMX_ST_COMMON, NMX_ST_GMC, NMX_ST_IH, NMX_ST_SMU,
		     NMX_ST_GFX, NMX_ST_SDMA, NMX_ST_LATE };
	for (unsigned i = 0; i < sizeof(st) / sizeof(st[0]); i++)
		m |= 1u << st[i];
	if (has_psp)
		m |= 1u << NMX_ST_PSP;
	return has_mes ? m | (1u << NMX_ST_MES) : m;
}

#define CHECK(cond) do { if (!(cond)) { snprintf(why, sizeof(why), "%s (ret %d, hung %d, stage %s, res %s, " \
	"boot %s, writes %u, resets %u, t %llu us, line \"%s\")", #cond, o.ret, o.hung, \
	nmx_safe_stage_name(o.c.fail_stage), nmx_safe_res_name(o.c.fail_res), nmx_safe_boot_name(o.c.boot), \
	o.s.writes, o.s.mode1_resets, (unsigned long long)o.s.t_us, o.s.line); return false; } } while (0)

/* ---- family arms: run once per card in fams[] -------------------------------------------------------------------- */
static bool f_healthy(const struct fam *f)
{
	attach(&o, F_NONE, f->dev, f->rev, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(o.known && !o.hung && o.ret == 0);
	CHECK((o.c.done_mask & ladder_mask(o.c.has_mes, o.c.has_psp)) == ladder_mask(o.c.has_mes, o.c.has_psp));
	/* a discrete card with a PSP loads its bootloader chain and sOS; an APU's sOS is already running; SI/CIK/VI
	   have no PSP at all */
	CHECK(o.s.bl_cmds == ((o.chip.apu || !o.c.has_psp) ? 0 : sim_chain_len(&o.chip) + 1));
	CHECK(o.s.smu_msgs == 2 && o.s.lines == 0 && !o.s.screen_blanked);
	CHECK(o.c.boot == ((o.chip.apu && o.c.has_psp) ? NMX_BOOT_APU : NMX_BOOT_COLD));
	/* only GC 11 and 12 have MES; the ladder must neither run it nor wait for it elsewhere */
	CHECK(o.s.stages_started[NMX_ST_MES] == (o.c.has_mes ? 1u : 0u));
	CHECK(o.s.stages_started[NMX_ST_PSP] == (o.c.has_psp ? 1u : 0u));
	return true;
}

static bool f_dead_in_psp(const struct fam *f)
{
	attach(&o, F_DEAD_IN_PSP, f->dev, f->rev, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.fail_stage == NMX_ST_PSP && o.c.fail_res == NMX_SAFE_EDEAD);
	CHECK(has(o.s.line, "stage=psp") && has(o.s.line, "result=device-gone"));
	return true;
}

static bool f_ring_nak(const struct fam *f)
{
	attach(&o, F_RING_NAK, f->dev, f->rev, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.fail_stage == NMX_ST_PSP && o.c.fail_res == NMX_SAFE_ENAK);
	/* the healthy chain takes ~50 ms of virtual time; running out amdgpu's 100 ms timeout would add 200 ms */
	CHECK(o.s.t_us < 120000);
	return true;
}

static bool f_smu_silent(const struct fam *f)
{
	attach(&o, F_SMU_SILENT, f->dev, f->rev, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.fail_stage == NMX_ST_SMU && o.s.stages_started[NMX_ST_GFX] == 0);
	CHECK(has(o.s.line, "stage=smu") && has(o.s.line, "result=timeout"));
	return true;
}

static bool f_gfx_fence_stuck(const struct fam *f)
{
	attach(&o, F_GFX_FENCE_STUCK, f->dev, f->rev, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.fail_stage == NMX_ST_GFX && o.c.fail_res == NMX_SAFE_EABORT);
	CHECK(o.s.fence_released && o.s.stages_started[NMX_ST_SDMA] == 0 && o.s.lines == 1);
	CHECK(o.s.t_us < 32000000ull);
	return true;
}

static bool f_missing_first_firmware(const struct fam *f)
{
	struct nmx_amd_chip c;
	struct nmx_fw_list l;
	static char name[NMX_FW_NAME];
	char want[NMX_FW_NAME + 16];

	if (!nmx_amd_chip_for(f->dev, f->rev, &c) || nmx_amd_firmware_for(&c, false, &l) == 0) {
		snprintf(why, sizeof(why), "no firmware list for %04x", f->dev);
		return false;
	}
	/* the first file with no alternative (an alternative would let the check pass, as amdgpu would) */
	{
		int i = 0;

		while (i < l.n - 1 && l.alt[i][0])
			i++;
		snprintf(name, sizeof(name), "%s", l.name[i]);
	}
	attach(&o, F_MISSING_FW, f->dev, f->rev, NMX_CONSOLE_ON_GPU, 2, name);
	snprintf(want, sizeof(want), "missing=%s", name);
	CHECK(!o.hung && o.ret != 0 && o.s.writes == 0 && has(o.s.line, "stage=firmware") && has(o.s.line, want));
	return true;
}

/* a discrete card that a driver brought up earlier this boot, drawing the console: never reset. An APU's sOS is
   always running at boot (the platform starts it); that is not mistaken for an earlier driver, and amdgpu never
   resets an APU on init: it comes up untouched. The APU half is amdgpu's own behaviour, so it holds upstream too;
   the discrete half is the guard. */
static bool f_running_firmware(const struct fam *f)
{
	attach(&o, F_PROVISIONED, f->dev, f->rev, NMX_CONSOLE_ON_GPU, 2, NULL);
	if (o.known && o.chip.apu) {
		CHECK(!o.hung && o.ret == 0 && o.s.mode1_resets == 0 && !o.s.screen_blanked);
		return true;
	}
	CHECK(!o.hung && o.ret != 0 && o.s.mode1_resets == 0 && !o.s.screen_blanked);
	CHECK(o.c.fail_stage == NMX_ST_RESET_GATE && has(o.s.line, "console=on-gpu"));
	return true;
}

struct farm { const char *name; bool (*fn)(const struct fam *); bool guard; bool guard_on_apu; bool needs_psp; };
static const struct farm farms[] = {
	{ "a healthy card comes up through every stage of its family's ladder with no failure line", f_healthy, false, false, false },
	{ "a card that falls off the bus at its first PSP command stops at psp as device-gone", f_dead_in_psp, true, true, true },
	{ "a PSP ring create answered with an error status fails at once as a firmware NAK", f_ring_nak, true, true, true },
	{ "an SMU that never answers ends its wait, stops at smu before GFX, and says so", f_smu_silent, true, true, false },
	{ "a GFX fence that never signals is cut at the gfx budget and nothing after gfx starts", f_gfx_fence_stuck, true, true, false },
	{ "a missing firmware file stops the attach before any register is written and names the file", f_missing_first_firmware, true, true, false },
	{ "running firmware is handled: a card a driver already started, under the console, is never reset; an APU comes up", f_running_firmware, true, false, false },
};

/* ---- cross-cutting arms ---------------------------------------------------------------------------------------- */
static bool line_fields(void)
{
	attach(&o, F_RING_NAK, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(o.s.lines == 1);
	CHECK(has(o.s.line, "nmxgpu stage=psp step=hw_init result=firmware-nak boot=cold reg=0x16080 val=0x80000004"));
	return true;
}

static bool dead_at_start(void)
{
	attach(&o, F_DEAD_AT_START, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.boot == NMX_BOOT_DEAD && o.s.writes == 0);
	return true;
}

static bool bl_never_ready(void)
{
	attach(&o, F_BL_NEVER_READY, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.boot == NMX_BOOT_BL_BUSY);
	CHECK(o.c.fail_stage == NMX_ST_PSP && has(o.s.line, "stage=psp") && has(o.s.line, "result=timeout"));
	return true;
}

static bool sos_never_alive(void)
{
	attach(&o, F_SOS_NEVER_ALIVE, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.s.sos_loads == 1);
	CHECK(has(o.s.line, "stage=psp") && has(o.s.line, "result=timeout") && has(o.s.line, "reg=0x16091"));
	return true;
}

static bool smu_fail_stops(void)
{
	attach(&o, F_SMU_FAIL, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.fail_stage == NMX_ST_SMU && o.s.stages_started[NMX_ST_GFX] == 0);
	return true;
}

static bool smu_all_ones(void)
{
	attach(&o, F_SMU_ALL_ONES, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.fail_stage == NMX_ST_SMU && o.c.fail_res == NMX_SAFE_EDEAD);
	return true;
}

static bool provisioned_console_unknown(void)
{
	attach(&o, F_PROVISIONED, 0x744C, 0xC8, NMX_CONSOLE_UNKNOWN, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.s.mode1_resets == 0 && has(o.s.line, "console=unknown"));
	return true;
}

static bool provisioned_elsewhere_reset(void)
{
	attach(&o, F_PROVISIONED, 0x73DF, 0xC1, NMX_CONSOLE_ELSEWHERE, 2, NULL);
	CHECK(!o.hung && o.ret == 0 && o.s.mode1_resets == 1 && o.s.sos_loads == 1);
	return true;
}

static bool provisioned_level3_reset(void)
{
	attach(&o, F_PROVISIONED, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 3, NULL);
	CHECK(!o.hung && o.ret == 0 && o.s.mode1_resets == 1);
	return true;
}

static bool kicker_refused(void)
{
	attach(&o, F_NONE, 0x7551, 0xC8, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.s.writes == 0 && has(o.s.line, "kicker"));
	attach(&o, F_NONE, 0x7551, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret == 0);
	return true;
}

static bool apple_native_refused(void)
{
	/* 73BF (RX 6800 XT) is in AMDRadeonX6000's IOPCIMatch; 73A5 (RX 6950 XT), the same die, is not */
	attach(&o, F_NONE, 0x73BF, 0xC1, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.s.writes == 0 && has(o.s.line, "chip=apple-native"));
	attach(&o, F_NONE, 0x73A5, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret == 0);
	return true;
}

static bool apple_native_list(void)
{
	/* every Tahoe 26.7.1 match is native; the cards Apple never shipped are not */
	static const uint16_t yes[] = { 0x67DF, 0x67FF, 0x687F, 0x66AF, 0x731F, 0x7340, 0x7360, 0x73BF, 0x73AF, 0x73FF };
	static const uint16_t no[] = { 0x6798, 0x6810, 0x699F, 0x73A5, 0x73DF, 0x73EF, 0x743F, 0x744C, 0x7480, 0x7550,
				       0x7590, 0x15BF, 0x1681 };
	for (unsigned i = 0; i < sizeof(yes) / sizeof(yes[0]); i++)
		CHECK(nmx_amd_apple_native(yes[i]));
	for (unsigned i = 0; i < sizeof(no) / sizeof(no[0]); i++)
		CHECK(!nmx_amd_apple_native(no[i]));
	return true;
}

static bool out_of_order(void)
{
	struct nmx_safe_regs r = sim_regs();

	setup(&o, F_NONE, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	nmx_safe_preflight(&o.c, &r, USEC_TIMEOUT);
	CHECK(nmx_safe_stage_begin(&o.c, NMX_ST_GFX, "hw_init") == NMX_SAFE_EORDER);
	CHECK(has(o.s.line, "stage=gfx") && has(o.s.line, "result=out-of-order"));
	return true;
}

static bool clock_stuck(void)
{
	enum nmx_safe_res r;

	setup(&o, F_CLOCK_STUCK, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	if (setjmp(o.s.hang)) {
		o.hung = true;
		CHECK(!o.hung);
	}
	/* C2PMSG_36 holds 0 and nothing sets it: the wait can only end by its own bound */
	r = nmx_safe_poll(&o.c, SIM_C2P(36), 1, 0xFFFFFFFFu, false, USEC_TIMEOUT, NULL);
	CHECK(r == NMX_SAFE_ETIME && o.s.reads <= 4ull * USEC_TIMEOUT + 1001);
	attach(&o, F_CLOCK_STUCK, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret == 0);
	return true;
}

static bool optional_and_display_off(void)
{
	attach(&o, F_NONE, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(o.ret == 0 && o.s.optional_runs == 0 && o.s.display_writes == 0);
	CHECK(o.s.stages_started[NMX_ST_DISPLAY] == 0 && o.s.stages_started[NMX_ST_OPTIONAL] == 0);
	return true;
}

static bool unposted_allowed(void)
{
	attach(&o, F_UNPOSTED, 0x7550, 0xC0, NMX_CONSOLE_ELSEWHERE, 2, NULL);
	CHECK(!o.hung && o.ret == 0 && o.c.boot == NMX_BOOT_UNPOSTED);
	return true;
}

static bool ids_resolve(void)
{
	static const struct { uint16_t d; uint8_t r; const char *die, *gfx; } ids[] = {
		{ 0x7550, 0xC0, "Navi 48", "gfx1201" }, { 0x7550, 0xC3, "Navi 48", "gfx1201" },
		{ 0x7551, 0xC0, "Navi 48", "gfx1201" }, { 0x7551, 0xC8, "Navi 48", "gfx1201" },
		{ 0x7590, 0xC0, "Navi 44", "gfx1200" }, { 0x7590, 0xDF, "Navi 44", "gfx1200" },
		{ 0x744C, 0xC8, "Navi 31", "gfx1100" }, { 0x7448, 0x00, "Navi 31", "gfx1100" },
		{ 0x745E, 0xCC, "Navi 31", "gfx1100" }, { 0x747E, 0xC8, "Navi 32", "gfx1101" },
		{ 0x7470, 0x00, "Navi 32", "gfx1101" }, { 0x7480, 0xCF, "Navi 33", "gfx1102" },
		{ 0x7489, 0x00, "Navi 33", "gfx1102" }, { 0x15BF, 0xC1, "Phoenix", "gfx1103" },
		{ 0x150E, 0xD1, "Strix Point", "gfx1150" }, { 0x73BF, 0xC1, "Navi 21", "gfx1030" },
		{ 0x73A5, 0xC0, "Navi 21", "gfx1030" }, { 0x73DF, 0xC1, "Navi 22", "gfx1031" },
		{ 0x73FF, 0xC7, "Navi 23", "gfx1032" }, { 0x743F, 0xC1, "Navi 24", "gfx1034" },
		{ 0x1681, 0xC1, "Rembrandt", "gfx1035" }, { 0x164E, 0xC1, "Raphael", "gfx1036" },
		{ 0x1506, 0xC1, "Mendocino", "gfx1037" }, { 0x163F, 0xAE, "Van Gogh", "gfx1033" },
		{ 0x15DD, 0xC1, "Raven", "gfx902" }, { 0x15D8, 0xC1, "Picasso", "gfx902" },
		{ 0x1636, 0xC1, "Renoir", "gfx90c" }, { 0x1638, 0xC1, "Cezanne", "gfx90c" },
		{ 0x15E7, 0xC1, "Barcelo", "gfx90c" }, { 0x164C, 0xC1, "Lucienne", "gfx90c" },
		{ 0x699F, 0xC7, "Polaris 12", "gfx803" }, { 0x67DF, 0xE7, "Polaris 10", "gfx803" },
		{ 0x67FF, 0xCF, "Polaris 11", "gfx803" }, { 0x694C, 0xC0, "Vega M", "gfx803" },
		{ 0x7300, 0xC8, "Fiji", "gfx803" }, { 0x6939, 0xF1, "Tonga", "gfx802" },
		{ 0x6900, 0x00, "Topaz", "gfx802" }, { 0x9874, 0xC4, "Carrizo", "gfx801" },
		{ 0x98E4, 0xC8, "Stoney", "gfx810" }, { 0x67B0, 0x00, "Hawaii", "gfx701" },
		{ 0x6658, 0x00, "Bonaire", "gfx704" }, { 0x1304, 0x00, "Kaveri", "gfx700" },
		{ 0x9830, 0x00, "Kabini", "gfx703" }, { 0x9851, 0x00, "Mullins", "gfx703" },
		{ 0x6798, 0x00, "Tahiti", "gfx600" }, { 0x6810, 0x00, "Pitcairn", "gfx601" },
		{ 0x6818, 0x00, "Pitcairn", "gfx601" }, { 0x683F, 0x00, "Verde", "gfx601" },
		{ 0x6611, 0x00, "Oland", "gfx602" }, { 0x6665, 0x00, "Hainan", "gfx602" },
	};
	for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		const struct nmx_amd_chip *c = nmx_amd_chip_lookup(ids[i].d, ids[i].r);
		CHECK(c != NULL && strcmp(c->codename, ids[i].die) == 0 && strcmp(c->gfx_target, ids[i].gfx) == 0);
	}
	CHECK(nmx_amd_chip_lookup(0x731F, 0xC1) == NULL);       /* RDNA 1: Apple's driver, not in the table */
	CHECK(nmx_amd_chip_lookup(0x687F, 0xC1) == NULL);       /* Vega 10 discrete: Apple's driver, not in the table */
	return true;
}

static bool fw_list_is(uint16_t dev, uint8_t rev, bool display, const char *const *want, int nwant,
		       const char *alt_of, const char *alt)
{
	struct nmx_amd_chip c;
	struct nmx_fw_list l;
	int k;

	CHECK(nmx_amd_chip_for(dev, rev, &c));
	k = nmx_amd_firmware_for(&c, display, &l);
	if (k != nwant) {
		snprintf(why, sizeof(why), "%04x: %d files, want %d (first %s)", dev, k, nwant, k ? l.name[0] : "-");
		return false;
	}
	for (int i = 0; i < k; i++) {
		if (strcmp(l.name[i], want[i]) != 0) {
			snprintf(why, sizeof(why), "%04x file %d: %s, want %s", dev, i, l.name[i], want[i]);
			return false;
		}
		if (alt_of && strcmp(l.name[i], alt_of) == 0 && strcmp(l.alt[i], alt) != 0) {
			snprintf(why, sizeof(why), "%04x: %s has alternative '%s', want %s", dev, alt_of, l.alt[i], alt);
			return false;
		}
	}
	return true;
}

/* each list is what amdgpu's init_microcode requests and fails without, file for file */
static bool firmware_names(void)
{
	static const char *const gfx1201[] = {
		"amdgpu/gc_12_0_1_pfp.bin", "amdgpu/gc_12_0_1_me.bin", "amdgpu/gc_12_0_1_mec.bin",
		"amdgpu/gc_12_0_1_rlc.bin", "amdgpu/gc_12_0_1_imu.bin",
		"amdgpu/gc_12_0_1_uni_mes.bin", "amdgpu/psp_14_0_3_sos.bin", "amdgpu/psp_14_0_3_ta.bin",
		"amdgpu/smu_14_0_3.bin", "amdgpu/sdma_7_0_1.bin", "amdgpu/dcn_4_0_1_dmcub.bin",
	};
	static const char *const gfx1100[] = {
		"amdgpu/gc_11_0_0_pfp.bin", "amdgpu/gc_11_0_0_me.bin", "amdgpu/gc_11_0_0_rlc.bin",
		"amdgpu/gc_11_0_0_mec.bin", "amdgpu/gc_11_0_0_imu.bin", "amdgpu/gc_11_0_0_mes_2.bin",
		"amdgpu/gc_11_0_0_mes1.bin", "amdgpu/psp_13_0_0_sos.bin", "amdgpu/psp_13_0_0_ta.bin",
		"amdgpu/smu_13_0_0.bin", "amdgpu/sdma_6_0_0.bin", "amdgpu/dcn_3_2_0_dmcub.bin",
	};
	static const char *const gfx1103[] = {      /* an APU: PSP toc + ta, no SMU firmware */
		"amdgpu/gc_11_0_1_pfp.bin", "amdgpu/gc_11_0_1_me.bin", "amdgpu/gc_11_0_1_rlc.bin",
		"amdgpu/gc_11_0_1_mec.bin", "amdgpu/gc_11_0_1_imu.bin", "amdgpu/gc_11_0_1_mes_2.bin",
		"amdgpu/gc_11_0_1_mes1.bin", "amdgpu/psp_13_0_4_toc.bin", "amdgpu/psp_13_0_4_ta.bin",
		"amdgpu/sdma_6_0_1.bin",
	};
	static const char *const gfx1031[] = {      /* RDNA 2: legacy names, CE, no IMU or MES */
		"amdgpu/navy_flounder_pfp.bin", "amdgpu/navy_flounder_me.bin", "amdgpu/navy_flounder_ce.bin",
		"amdgpu/navy_flounder_rlc.bin", "amdgpu/navy_flounder_mec.bin", "amdgpu/navy_flounder_sos.bin",
		"amdgpu/navy_flounder_ta.bin", "amdgpu/navy_flounder_smc.bin", "amdgpu/navy_flounder_sdma.bin",
		"amdgpu/navy_flounder_dmcub.bin",
	};
	static const char *const gfx1035[] = {      /* Rembrandt: yellow_carp, PSP toc + ta, no SMU firmware */
		"amdgpu/yellow_carp_pfp.bin", "amdgpu/yellow_carp_me.bin", "amdgpu/yellow_carp_ce.bin",
		"amdgpu/yellow_carp_rlc.bin", "amdgpu/yellow_carp_mec.bin", "amdgpu/yellow_carp_toc.bin",
		"amdgpu/yellow_carp_ta.bin", "amdgpu/yellow_carp_sdma.bin",
	};
	if (!fw_list_is(0x7550, 0xC0, true, gfx1201, 11, NULL, NULL)) return false;
	if (!fw_list_is(0x744C, 0xC8, true, gfx1100, 12, "amdgpu/gc_11_0_0_mes_2.bin", "amdgpu/gc_11_0_0_mes.bin"))
		return false;
	if (!fw_list_is(0x15BF, 0xC1, false, gfx1103, 10, NULL, NULL)) return false;
	if (!fw_list_is(0x73DF, 0xC1, true, gfx1031, 10, NULL, NULL)) return false;
	if (!fw_list_is(0x1681, 0xC1, false, gfx1035, 8, NULL, NULL)) return false;
	return true;
}

static bool rlc_1_for_rev_ce(void)
{
	struct nmx_amd_chip c;
	struct nmx_fw_list l;
	bool ce = false, plain = false;
	int k, i;

	CHECK(nmx_amd_chip_for(0x744C, 0xCE, &c));
	k = nmx_amd_firmware_for(&c, false, &l);
	for (i = 0; i < k; i++)
		ce |= strcmp(l.name[i], "amdgpu/gc_11_0_0_rlc_1.bin") == 0;
	CHECK(nmx_amd_chip_for(0x744C, 0xC8, &c));
	k = nmx_amd_firmware_for(&c, false, &l);
	for (i = 0; i < k; i++)
		plain |= strcmp(l.name[i], "amdgpu/gc_11_0_0_rlc.bin") == 0;
	CHECK(ce && plain);
	return true;
}

static bool mes_fallback_accepted(void)
{
	/* only gc_11_0_3_mes.bin installed (no _mes_2): amdgpu falls back to it, so the check must accept it */
	attach(&o, F_MISSING_FW, 0x747E, 0xC8, NMX_CONSOLE_ON_GPU, 2, "amdgpu/gc_11_0_3_mes_2.bin");
	CHECK(!o.hung && o.ret == 0);
	return true;
}

/* GCN 1-3 and the Vega APUs, from gfx_v6..v9_0, gmc_v6..v8_0, cik_sdma/sdma_v3_0, si_dpm/amdgpu_cgs and psp_v10/v12 */
static bool firmware_names_gcn(void)
{
	static const char *const pitcairn[] = {
		"amdgpu/pitcairn_pfp.bin", "amdgpu/pitcairn_me.bin", "amdgpu/pitcairn_ce.bin", "amdgpu/pitcairn_rlc.bin",
		"amdgpu/pitcairn_mc.bin", "amdgpu/pitcairn_smc.bin",
	};
	static const char *const hawaii[] = {
		"amdgpu/hawaii_pfp.bin", "amdgpu/hawaii_me.bin", "amdgpu/hawaii_ce.bin", "amdgpu/hawaii_mec.bin",
		"amdgpu/hawaii_rlc.bin", "amdgpu/hawaii_mc.bin", "amdgpu/hawaii_sdma.bin", "amdgpu/hawaii_sdma1.bin",
		"amdgpu/hawaii_smc.bin",
	};
	static const char *const polaris12[] = {
		"amdgpu/polaris12_pfp.bin", "amdgpu/polaris12_me.bin", "amdgpu/polaris12_ce.bin", "amdgpu/polaris12_mec.bin",
		"amdgpu/polaris12_rlc.bin", "amdgpu/polaris12_mc.bin", "amdgpu/polaris12_sdma.bin",
		"amdgpu/polaris12_sdma1.bin", "amdgpu/polaris12_smc.bin",
	};
	static const char *const stoney[] = {       /* an APU with one SDMA engine: no MC, no SMC, no sdma1 */
		"amdgpu/stoney_pfp.bin", "amdgpu/stoney_me.bin", "amdgpu/stoney_ce.bin", "amdgpu/stoney_mec.bin",
		"amdgpu/stoney_rlc.bin", "amdgpu/stoney_sdma.bin",
	};
	static const char *const raven[] = {
		"amdgpu/raven_pfp.bin", "amdgpu/raven_me.bin", "amdgpu/raven_ce.bin", "amdgpu/raven_rlc.bin",
		"amdgpu/raven_mec.bin", "amdgpu/raven_asd.bin", "amdgpu/raven_ta.bin", "amdgpu/raven_sdma.bin",
	};
	static const char *const picasso[] = {
		"amdgpu/picasso_pfp.bin", "amdgpu/picasso_me.bin", "amdgpu/picasso_ce.bin", "amdgpu/picasso_rlc.bin",
		"amdgpu/picasso_mec.bin", "amdgpu/picasso_asd.bin", "amdgpu/picasso_ta.bin", "amdgpu/picasso_sdma.bin",
	};
	/* Renoir (1636): GC and SDMA say renoir; its MP0 12.0.1 is named green_sardine by amdgpu's legacy naming */
	static const char *const renoir[] = {
		"amdgpu/renoir_pfp.bin", "amdgpu/renoir_me.bin", "amdgpu/renoir_ce.bin", "amdgpu/renoir_rlc.bin",
		"amdgpu/renoir_mec.bin", "amdgpu/green_sardine_asd.bin", "amdgpu/green_sardine_ta.bin",
		"amdgpu/renoir_sdma.bin",
	};
	static const char *const cezanne[] = {
		"amdgpu/green_sardine_pfp.bin", "amdgpu/green_sardine_me.bin", "amdgpu/green_sardine_ce.bin",
		"amdgpu/green_sardine_rlc.bin", "amdgpu/green_sardine_mec.bin", "amdgpu/green_sardine_asd.bin",
		"amdgpu/green_sardine_ta.bin", "amdgpu/green_sardine_sdma.bin",
	};
	if (!fw_list_is(0x6818, 0x00, false, pitcairn, 6, "amdgpu/pitcairn_mc.bin", "amdgpu/si58_mc.bin")) return false;
	if (!fw_list_is(0x6818, 0x00, false, pitcairn, 6, "amdgpu/pitcairn_smc.bin", "amdgpu/pitcairn_k_smc.bin"))
		return false;
	if (!fw_list_is(0x67B0, 0x00, false, hawaii, 9, "amdgpu/hawaii_smc.bin", "amdgpu/hawaii_k_smc.bin")) return false;
	if (!fw_list_is(0x699F, 0xC7, false, polaris12, 9, "amdgpu/polaris12_mc.bin",
			"amdgpu/polaris12_k_mc.bin|amdgpu/polaris12_32_mc.bin"))
		return false;
	if (!fw_list_is(0x699F, 0xC7, false, polaris12, 9, "amdgpu/polaris12_pfp.bin", "amdgpu/polaris12_pfp_2.bin"))
		return false;
	if (!fw_list_is(0x98E4, 0xC8, false, stoney, 6, NULL, NULL)) return false;
	if (!fw_list_is(0x15DD, 0xC1, false, raven, 8, "amdgpu/raven_rlc.bin",
			"amdgpu/raven_rlc_am4.bin|amdgpu/raven_kicker_rlc.bin"))
		return false;
	if (!fw_list_is(0x15D8, 0xC1, false, picasso, 8, NULL, NULL)) return false;
	if (!fw_list_is(0x1636, 0xC1, false, renoir, 8, NULL, NULL)) return false;
	if (!fw_list_is(0x1638, 0xC1, false, cezanne, 8, NULL, NULL)) return false;
	return true;
}

static bool polaris_native_split(void)
{
	/* 67DF (RX 470/480/570/580) is in AMD9500Controller's IOPCIMatch; 699F (RX 550, Polaris 12) is not */
	attach(&o, F_NONE, 0x67DF, 0xE7, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.s.writes == 0 && has(o.s.line, "chip=apple-native"));
	attach(&o, F_NONE, 0x699F, 0xC7, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret == 0);
	return true;
}

static bool gcn_dead_and_unposted(void)
{
	/* no PSP to ask: CONFIG_MEMSIZE all ones is a dead card, zero an unposted one that amdgpu will post */
	attach(&o, F_DEAD_AT_START, 0x6798, 0x00, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.c.boot == NMX_BOOT_DEAD && o.s.writes == 0);
	attach(&o, F_UNPOSTED, 0x6818, 0x00, NMX_CONSOLE_ELSEWHERE, 2, NULL);
	CHECK(!o.hung && o.ret == 0 && o.c.boot == NMX_BOOT_UNPOSTED);
	return true;
}

static bool gcn_gfx_without_smc_block(void)
{
	/* amdgpu.dpm=0 leaves SI/CIK/VI without an SMC block: GFX must be allowed to start right after IH */
	struct nmx_safe_regs r = sim_regs();
	enum nmx_stage st[] = { NMX_ST_COMMON, NMX_ST_GMC, NMX_ST_IH };

	setup(&o, F_NONE, 0x6818, 0x00, NMX_CONSOLE_ELSEWHERE, 2, NULL);
	nmx_safe_preflight(&o.c, &r, USEC_TIMEOUT);
	for (unsigned i = 0; i < 3; i++) {
		CHECK(nmx_safe_stage_begin(&o.c, st[i], "hw_init") == NMX_SAFE_OK);
		nmx_safe_stage_end(&o.c, NMX_SAFE_OK);
	}
	CHECK(nmx_safe_stage_begin(&o.c, NMX_ST_GFX, "hw_init") == NMX_SAFE_OK);
	return true;
}

/* ---- arms for the review's findings (amd-review-1103): each fails on the code before its fix -------------------- */

/* H1: soc15_need_reset_on_init is always true on Renoir, and soc15 resets it by GFX-only mode 2 */
static bool renoir_mode2_under_console(void)
{
	attach(&o, F_NONE, 0x1636, 0xC1, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret == 0 && o.s.mode2_resets == 1 && o.s.mode1_resets == 0 && !o.s.screen_blanked);
	return true;
}

/* H3: the abort stops the GPU's DMA before any fence is released */
static bool halt_before_release(void)
{
	attach(&o, F_GFX_FENCE_STUCK, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.s.fence_released && !o.s.bus_master && !o.s.released_while_dma);
	return true;
}

/* H4: the registry device-id is what Apple's driver matches; an RX 550 (699F) spoofed to 67FF is Apple's */
static bool spoofed_id_left_to_apple(void)
{
	setup(&o, F_NONE, 0x699F, 0xC7, NMX_CONSOLE_ON_GPU, 2, NULL);
	o.c.policy.registry_device = 0x67FF;
	if (setjmp(o.s.hang)) {
		o.hung = true;
		CHECK(!o.hung);
	}
	o.ret = sim_attach(&o.s, &o.c, &o.chip, USEC_TIMEOUT);
	CHECK(o.ret != 0 && o.s.writes == 0 && has(o.s.line, "chip=apple-native"));
	return true;
}

/* M1: after the attach, an all-ones blip (a reset, a link retrain) is one wait's result, not the device's fate */
static bool runtime_blip_recovers(void)
{
	enum nmx_safe_res r;

	attach(&o, F_NONE, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(o.ret == 0);
	nmx_safe_attach_done(&o.c, true);
	o.s.dead = true;
	(void)nmx_safe_poll(&o.c, SIM_C2P(35), 0x80000000u, 0x80000000u, false, USEC_TIMEOUT, NULL);
	o.s.dead = false;
	r = nmx_safe_poll(&o.c, SIM_C2P(35), 0x80000000u, 0x80000000u, false, USEC_TIMEOUT, NULL);
	CHECK(r == NMX_SAFE_OK && nmx_safe_stage_begin(&o.c, NMX_ST_GFX, "resume") == NMX_SAFE_OK);
	return true;
}

/* M2: never time out sooner than upstream's usec_timeout iterations of read + udelay(1) */
static bool wait_at_least_upstream(void)
{
	enum nmx_safe_res r;

	setup(&o, F_NONE, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	r = nmx_safe_poll(&o.c, SIM_C2P(36), 1, 0xFFFFFFFFu, false, USEC_TIMEOUT, NULL);
	CHECK(r == NMX_SAFE_ETIME && o.s.reads >= USEC_TIMEOUT);
	return true;
}

/* M3: psp_v13_0_wait_for_bootloader's C2PMSG_35 wait (mask 0xFFFFFFFF) rides out a transient low-bit status */
static bool rdna3_bootloader_transient(void)
{
	enum nmx_safe_res r;

	setup(&o, F_NONE, 0x744C, 0xC8, NMX_CONSOLE_ON_GPU, 2, NULL);
	o.s.c2p35 = 0x80000005u;
	sim_schedule_write(&o.s, SIM_C2P(35), 0x80000000u, 500);
	r = nmx_safe_poll(&o.c, SIM_C2P(35), 0x80000000u, 0xFFFFFFFFu, false, USEC_TIMEOUT, NULL);
	CHECK(r == NMX_SAFE_OK);
	return true;
}

/* M5: level 2 with the console on this GPU and no display block: memory clocks are held */
static bool clocks_pinned_for_console(void)
{
	setup(&o, F_NONE, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(nmx_safe_pin_clocks(&o.c));
	setup(&o, F_NONE, 0x7550, 0xC0, NMX_CONSOLE_ELSEWHERE, 1, NULL);
	CHECK(!nmx_safe_pin_clocks(&o.c));      /* the display block runs there and reports its displays */
	return true;
}

/* M6: a failed attach under the console skips SMU and GMC teardown (MMHUB TLB and VM stay as the GOP left them) */
static bool failed_attach_keeps_scanout_path(void)
{
	attach(&o, F_SMU_FAIL, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(o.ret != 0 && nmx_safe_skip_fini(&o.c, NMX_BLK_SMU) && nmx_safe_skip_fini(&o.c, NMX_BLK_GMC));
	CHECK(!nmx_safe_skip_fini(&o.c, NMX_BLK_GFX));
	attach(&o, F_SMU_FAIL, 0x7550, 0xC0, NMX_CONSOLE_ELSEWHERE, 2, NULL);
	CHECK(!nmx_safe_skip_fini(&o.c, NMX_BLK_GMC));
	return true;
}

/* M7: a Picasso/Raven whose internal revision is 0x8 or more is Raven2/Dali/Pollock and needs raven2_* firmware */
static bool raven2_by_revision(void)
{
	struct nmx_amd_chip c;
	struct nmx_fw_list l;
	bool gc = false, psp = false, sdma = false;

	CHECK(nmx_amd_chip_for(0x15D8, 0xC1, &c));
	nmx_amd_chip_apply_rev(&c, 0x8);
	for (int i = 0, k = nmx_amd_firmware_for(&c, false, &l); i < k; i++) {
		gc |= !strcmp(l.name[i], "amdgpu/raven2_pfp.bin");
		psp |= !strcmp(l.name[i], "amdgpu/raven2_asd.bin");
		sdma |= !strcmp(l.name[i], "amdgpu/raven2_sdma.bin");
	}
	CHECK(gc && psp && sdma);
	CHECK(nmx_amd_chip_for(0x15D8, 0xC1, &c));
	nmx_amd_chip_apply_rev(&c, 0x1);
	CHECK(nmx_amd_firmware_for(&c, false, &l) > 0 && !strcmp(l.name[0], "amdgpu/picasso_pfp.bin"));
	return true;
}

/* M8: the W7900D (744B rev 00) needs kicker firmware this amdgpu cannot select */
static bool w7900d_kicker_refused(void)
{
	attach(&o, F_NONE, 0x744B, 0x00, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret != 0 && o.s.writes == 0 && has(o.s.line, "kicker"));
	attach(&o, F_NONE, 0x744C, 0xC8, NMX_CONSOLE_ON_GPU, 2, NULL);
	CHECK(!o.hung && o.ret == 0);
	return true;
}

/* L6: a block amdgpu reports absent (amdgpu.dpm=0: no SMU) does not leave the later stages out of order */
static bool absent_block_does_not_stall(void)
{
	struct nmx_safe_regs r = sim_regs();
	enum nmx_stage st[] = { NMX_ST_COMMON, NMX_ST_GMC, NMX_ST_IH, NMX_ST_PSP };

	setup(&o, F_NONE, 0x7550, 0xC0, NMX_CONSOLE_ON_GPU, 2, NULL);
	nmx_safe_preflight(&o.c, &r, USEC_TIMEOUT);
	for (unsigned i = 0; i < 4; i++) {
		CHECK(nmx_safe_stage_begin(&o.c, st[i], "hw_init") == NMX_SAFE_OK);
		nmx_safe_stage_end(&o.c, NMX_SAFE_OK);
	}
	nmx_safe_stage_absent(&o.c, NMX_ST_SMU);
	CHECK(nmx_safe_stage_begin(&o.c, NMX_ST_GFX, "hw_init") == NMX_SAFE_OK);
	return true;
}

/* ---- the runner ------------------------------------------------------------------------------------------------- */
struct arm { const char *name; bool (*fn)(void); bool guard; };

static const struct arm arms[] = {
	{ "the failure line carries stage, step, result, boot state, register and value", line_fields, true },
	{ "a card that reads all ones from power-on is classified dead and never written to", dead_at_start, false },
	{ "a bootloader that never becomes ready ends inside amdgpu's ten retries and the line names psp", bl_never_ready, true },
	{ "an sOS that never signs life ends its wait and the line names psp and C2PMSG_81", sos_never_alive, true },
	{ "an SMU that answers 0xFF stops the attach at smu before GFX runs (amdgpu's own behaviour)", smu_fail_stops, false },
	{ "an SMU response register that reads all ones is a gone device, not an answer", smu_all_ones, true },
	{ "a console that could not be located counts as on this GPU, so the card is not reset", provisioned_console_unknown, true },
	{ "a provisioned RDNA 2 card with the console elsewhere is reset as amdgpu does, then comes up", provisioned_elsewhere_reset, false },
	{ "at handover level 3 a provisioned card is reset as amdgpu does, then comes up", provisioned_level3_reset, false },
	{ "the R9600D (kicker revision 0xC8) is refused before any write; the R9700 (0xC0) on the same die is not", kicker_refused, true },
	{ "an RX 6800 XT (73BF), which Apple's own driver runs, is refused before any write; an RX 6950 XT (73A5) is not", apple_native_refused, true },
	{ "the Apple-native list is exactly Tahoe's IOPCIMatch IDs: Polaris, Vega, Navi 1x, some Navi 21/23", apple_native_list, false },
	{ "a stage started before its prerequisites is refused as out of order", out_of_order, true },
	{ "a clock that never moves still ends every wait by the iteration cap, and a healthy card still comes up", clock_stuck, false },
	{ "media blocks stay off and the display block never starts below handover level 3", optional_and_display_off, true },
	{ "an unposted card is noted and amdgpu's own post is allowed", unposted_allowed, false },
	{ "every GCN 1-3, Vega APU, RDNA 2, 3, 3.5 and 4 ID resolves to its die and gfx target; RDNA 1 and Vega dGPU do not", ids_resolve, false },
	{ "the firmware lists for Pitcairn, Hawaii, Polaris 12, Stoney, Raven, Picasso, Renoir and Cezanne match amdgpu's, alternatives included", firmware_names_gcn, false },
	{ "an RX 580 (67DF), which Apple's own driver runs, is refused before any write; an RX 550 (699F) is not", polaris_native_split, true },
	{ "without a PSP, a card reading all ones is dead and never written; one with no memory size is unposted and allowed", gcn_dead_and_unposted, false },
	{ "on SI/CIK/VI with amdgpu.dpm=0 (no SMC block) GFX may start right after IH", gcn_gfx_without_smc_block, false },
	{ "a Renoir-class APU drawing the console attaches at level 2: its reset on init is a GFX-only mode 2, allowed", renoir_mode2_under_console, false },
	{ "a budget abort stops the GPU's DMA (bus mastering off) before it releases any fence", halt_before_release, true },
	{ "an RX 550 (699F) whose device-id property is spoofed to 67FF is left to Apple's driver", spoofed_id_left_to_apple, true },
	{ "after a successful attach, an all-ones blip does not poison later waits or stages", runtime_blip_recovers, false },
	{ "a wait never times out before upstream's usec_timeout iterations", wait_at_least_upstream, false },
	{ "an RDNA 3 bootloader wait (mask 0xFFFFFFFF) rides out a transient status instead of failing as a NAK", rdna3_bootloader_transient, false },
	{ "level 2 with the console on the GPU and no display block holds the memory clocks", clocks_pinned_for_console, true },
	{ "a failed attach under the console skips SMU and GMC teardown, and only there", failed_attach_keeps_scanout_path, true },
	{ "a Raven or Picasso with internal revision 0x8 or more is checked against raven2 firmware", raven2_by_revision, false },
	{ "a Pro W7900D (744B rev 00, kicker) is refused before any write; an RX 7900 XTX (744C) is not", w7900d_kicker_refused, true },
	{ "a block amdgpu reports absent (no SMU with amdgpu.dpm=0) does not leave later stages out of order", absent_block_does_not_stall, false },
	{ "the firmware lists for gfx1201, gfx1100, gfx1103, gfx1031 and gfx1035 match amdgpu's requests file for file", firmware_names, false },
	{ "an RX 7900 revision 0xCE needs gc_11_0_0_rlc_1.bin and the other revisions gc_11_0_0_rlc.bin", rlc_1_for_rev_ce, false },
	{ "an RDNA 3 card with only the fallback MES image (no mes_2) passes the firmware check, as amdgpu accepts it", mes_fallback_accepted, false },
};

static unsigned bad, guards_fired, total;

static void report(const char *name, bool pass, bool guard)
{
	total++;
	if (!old_build) {
		printf("%s  %s%s%s\n", pass ? "PASS" : "FAIL", name, pass ? "" : "\n      ", pass ? "" : why);
		bad += !pass;
		return;
	}
	/* upstream must fail every guard arm (the guard is what passes it) and pass every positive control */
	{
		bool met = guard ? !pass : pass;

		printf("%s  %s %s%s%s\n", met ? "ok  " : "MISS", guard ? "[guard fails upstream]" : "[both]", name,
		       (guard && !pass) ? "\n      upstream: " : (met ? "" : "\n      "), (guard && !pass) || !met ? why : "");
		bad += !met;
		guards_fired += guard && !pass;
	}
}

int main(void)
{
	char name[320];

	printf("safe attach, %s build\n", old_build ? "UPSTREAM (negative control)" : "safe");
	for (unsigned i = 0; i < sizeof(arms) / sizeof(arms[0]); i++) {
		why[0] = 0;
		report(arms[i].name, arms[i].fn(), arms[i].guard);
	}
	for (unsigned f = 0; f < sizeof(fams) / sizeof(fams[0]); f++) {
		struct nmx_amd_chip c;
		const bool known = nmx_amd_chip_for(fams[f].dev, fams[f].rev, &c);
		const bool apu = known && c.apu;
		const bool psp = known && nmx_amd_has_psp(&c);

		for (unsigned i = 0; i < sizeof(farms) / sizeof(farms[0]); i++) {
			if (farms[i].needs_psp && !psp)
				continue;   /* SI/CIK/VI have no PSP: those failures cannot happen there */
			why[0] = 0;
			snprintf(name, sizeof(name), "%s: %s", fams[f].tag, farms[i].name);
			report(name, farms[i].fn(&fams[f]), apu ? farms[i].guard_on_apu : farms[i].guard);
		}
	}
	if (old_build)
		printf("negative control: %u guard arms failed upstream as required; %u expectations missed\n", guards_fired,
		       bad);
	else
		printf("%u of %u arms pass\n", total - bad, total);
	return bad ? 1 : 0;
}
