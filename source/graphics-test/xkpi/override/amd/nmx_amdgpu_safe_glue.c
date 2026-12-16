/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 (ported portions: MIT, see THIRD_PARTY.md) */
/*
 * Safe attach, the amdgpu side: maps amdgpu onto the portable core (nmx_amdgpu_safe.c) and is the only file that
 * knows both. amdgpu reaches it through the edits fork_amdgpu.py makes:
 *
 *   amdgpu_device.c  amdgpu_device_ip_early_init, after IP discovery  -> nmx_amdgpu_safe_early()
 *                    amdgpu_device_init, the reset on init             -> nmx_amdgpu_safe_reset_gate() / _reset_done()
 *   amdgpu_psp.c     psp_wait_for                                      -> nmx_amdgpu_safe_psp_wait()
 *   smu_cmn.c        __smu_cmn_poll_stat                               -> nmx_amdgpu_safe_smu_poll()
 *
 * and the kext (nmx_kext.cpp) through nmx_amdgpu_safe_set_policy() before the attach, nmx_amdgpu_safe_attach_end()
 * after it, and nmx_amdgpu_stage_hook, which keeps the failure line in NVRAM.
 *
 * Every device gets bounded waits and the reset decision. The ladder (stage order, budgets, the firmware check, the
 * preflight, skipped optional blocks) runs for GCN 1-3 (SI, CIK, VI: by asic_type, they have no IP discovery), the
 * GC 9 APUs (Raven to Cezanne), GC 10.3 (RDNA 2), GC 11 (RDNA 3, 3.5) and GC 12 (RDNA 4), discrete and APU. Vega and
 * RDNA 1 discrete cards are Apple's (nmx_amd_apple_native) and keep amdgpu's behaviour apart from the waits.
 */
#include "amdgpu.h"
#include "amdgpu_ring.h"
#include "soc15_common.h"
#include <linux/firmware.h>
#include <linux/ktime.h>
#include <linux/slab.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include "nmx_amdgpu_safe.h"
#include "nmx_amdgpu_safe_glue.h"
#include "nmx_hang_policy.h"

/* set by the kext: keeps the failure line in NVRAM (nullmoth-gpu-stage) */
void (*nmx_amdgpu_stage_hook)(const char *line);

/* set by the kext before each attach, from its console check and the user's opt-in level */
static struct nmx_safe_policy g_policy = { NMX_CONSOLE_UNKNOWN, 2, true, false, false, 0 };

/*
 * The kext serialises attaches with one lock held from set_policy to attach_end (nmx_kext.cpp), so this policy and
 * the watchdog belong to exactly one attach at a time; two AMD GPUs never see each other's console decision.
 */
void nmx_amdgpu_safe_set_policy(int console, int level, int allow_native, int registry_device)
{
	g_policy.registry_device = (uint16_t)registry_device;
	g_policy.console = (console == NMX_CONSOLE_ELSEWHERE || console == NMX_CONSOLE_ON_GPU) ? (enum nmx_console)console
											       : NMX_CONSOLE_UNKNOWN;
	g_policy.level = level;
	g_policy.skip_optional = true;
	g_policy.allow_reset = level >= 3;
	g_policy.allow_native = allow_native != 0;
}

/*
 * Job timeouts and recovery, before the attach: amdgpu reads amdgpu_lockup_timeout when it initialises a device
 * (amdgpu_device_get_job_timeout_settings) and amdgpu_gpu_recovery whenever a job times out. Nothing is written for a
 * request of 0, so a Mac without the boot-args keeps amdgpu's own behaviour.
 */
void nmx_amdgpu_set_hang_policy(unsigned hang_ms, int force_recovery)
{
	if (hang_ms != 0) {
		char param[NMX_HANG_PARAM_MAX];

		if (nmx_hang_timeout_param(hang_ms, param, sizeof(param)) != 0) {
			strlcpy(amdgpu_lockup_timeout, param, AMDGPU_MAX_TIMEOUT_PARAM_LENGTH);
			printf("NullMoth GPU: job timeout %s ms (gfx, compute, sdma, video)\n", param);
		}
	}
	if (force_recovery) {
		amdgpu_gpu_recovery = nmx_hang_recovery_param(1);
		printf("NullMoth GPU: GPU recovery forced on\n");
	}
}

/* ---- one record per device ------------------------------------------------------------------------------------ */
#define NMX_SAFE_DEVS 4
#define NMX_SAFE_WATCH_MS 500   /* the watchdog's period; a stage overrun is noticed within this */

struct nmx_safe_dev {
	struct amdgpu_device *adev;
	struct nmx_safe_ctx ctx;
	struct delayed_work wd;
	bool wd_on;
	bool wd_stop;
	bool attaching;             /* between nmx_amdgpu_safe_early and attach_end */
	/* the fence release (watchdog thread) and amdgpu's teardown (attach thread) exclude each other: once teardown
	   has begun the rings may be freed, and the release must not walk them */
	struct mutex release_lock;
	bool lock_ready;
	bool teardown;
};
static struct nmx_safe_dev g_devs[NMX_SAFE_DEVS];

static struct nmx_safe_dev *dev_of(struct amdgpu_device *adev)
{
	int i;

	for (i = 0; i < NMX_SAFE_DEVS; i++)
		if (g_devs[i].adev == adev)
			return &g_devs[i];
	return NULL;
}

/* ---- the core's hooks ------------------------------------------------------------------------------------------- */
static uint32_t hal_rreg(void *cookie, uint32_t dw)
{
	struct amdgpu_device *adev = cookie;

	/* before the ASIC's own pcie_rreg is installed a read past the MMIO BAR would BUG(): read it as a dead device */
	if ((uint64_t)dw * 4 >= (uint64_t)adev->rmmio_size)
		return 0xFFFFFFFFu;
	return RREG32(dw);
}

static uint64_t hal_now_us(void *cookie)
{
	(void)cookie;
	return (unsigned long long)ktime_get_ns() / 1000ull;
}

static void hal_delay_us(void *cookie, uint32_t us)
{
	(void)cookie;
	udelay(us);
}

static void hal_record(void *cookie, const char *line)
{
	struct amdgpu_device *adev = cookie;

	dev_err(adev->dev, "%s\n", line);
	if (nmx_amdgpu_stage_hook)
		nmx_amdgpu_stage_hook(line);
}

/*
 * A stage over budget is usually stuck in a fence wait (a ring test, a buffer clear through SDMA) that no register
 * poll can see. amdgpu's own answer to a hung engine is to signal every outstanding fence of every ring
 * (amdgpu_device_pre_asic_reset -> amdgpu_fence_driver_force_completion); the same release ends the wait here, and
 * the block then fails its ring test and returns an error up the ladder.
 */
/*
 * Stop the GPU before anything it may still be using is released. Bus mastering off ends every DMA the GPU can do
 * to host memory (GTT pages, IB buffers), which is what freed memory could be overwritten by; no_hw_access makes
 * amdgpu skip register access from here on, so the teardown that follows cannot reprogram the hubs the console is
 * scanned out through either. The device is not used again this boot: the attach is failing.
 */
static void hal_halt(void *cookie)
{
	struct amdgpu_device *adev = cookie;

	pci_clear_master(adev->pdev);
	adev->no_hw_access = true;
	dev_err(adev->dev, "safe attach: stage over budget; GPU DMA stopped before its waiters are released\n");
}

static void hal_on_abort(void *cookie)
{
	struct amdgpu_device *adev = cookie;
	struct nmx_safe_dev *d;
	int i;

	for (d = NULL, i = 0; i < NMX_SAFE_DEVS; i++)
		if (g_devs[i].adev == adev)
			d = &g_devs[i];
	if (d == NULL || !d->lock_ready)
		return;
	mutex_lock(&d->release_lock);
	if (d->teardown) {      /* the rings may already be gone: nothing to release */
		mutex_unlock(&d->release_lock);
		return;
	}

	for (i = 0; i < AMDGPU_MAX_RINGS; i++) {
		struct amdgpu_ring *ring = adev->rings[i];

		if (ring == NULL || !ring->fence_drv.initialized)
			continue;
		amdgpu_fence_driver_force_completion(ring);
	}
	mutex_unlock(&d->release_lock);
}

static bool hal_fw_exists(void *cookie, const char *name)
{
	struct amdgpu_device *adev = cookie;
	const struct firmware *fw = NULL;

	if (firmware_request_nowarn(&fw, name, adev->dev) != 0 || fw == NULL)
		return false;
	release_firmware(fw);
	return true;
}

/* ---- the watchdog: ends a stage that never returns ---------------------------------------------------------------- */
static void watch(struct work_struct *w)
{
	struct nmx_safe_dev *d = container_of(to_delayed_work(w), struct nmx_safe_dev, wd);

	if (d->wd_stop)
		return;
	if (nmx_safe_tick(&d->ctx))
		return;         /* aborted: the waits and the released fences take it from here */
	schedule_delayed_work(&d->wd, msecs_to_jiffies(NMX_SAFE_WATCH_MS));
}

void nmx_amdgpu_safe_attach_end(int ok)
{
	int i;

	for (i = 0; i < NMX_SAFE_DEVS; i++) {
		struct nmx_safe_dev *d = &g_devs[i];

		if (!d->attaching)
			continue;
		if (d->wd_on) {
			d->wd_stop = true;
			cancel_delayed_work_sync(&d->wd);
			d->wd_on = false;
		}
		d->attaching = false;
		nmx_safe_attach_done(&d->ctx, ok != 0);
		if (!ok) {
			/* amdgpu has torn the device down: free the record for the next attach (shadows stay, bounded) */
			if (d->lock_ready)
				mutex_destroy(&d->release_lock);
			memset(d, 0, sizeof(*d));
		}
	}
}

/* ---- block wrappers --------------------------------------------------------------------------------------------- */
struct nmx_shadow {
	struct amdgpu_ip_block_version ver;     /* what ip_block->version points at after wrapping */
	struct amd_ip_funcs funcs;
	const struct amd_ip_funcs *orig;
	struct nmx_safe_dev *dev;
	enum nmx_block kind;
};

static enum nmx_block kind_of(enum amd_ip_block_type t)
{
	switch (t) {
	case AMD_IP_BLOCK_TYPE_COMMON: return NMX_BLK_COMMON;
	case AMD_IP_BLOCK_TYPE_GMC: return NMX_BLK_GMC;
	case AMD_IP_BLOCK_TYPE_IH: return NMX_BLK_IH;
	case AMD_IP_BLOCK_TYPE_PSP: return NMX_BLK_PSP;
	case AMD_IP_BLOCK_TYPE_SMC: return NMX_BLK_SMU;
	case AMD_IP_BLOCK_TYPE_GFX: return NMX_BLK_GFX;
	case AMD_IP_BLOCK_TYPE_SDMA: return NMX_BLK_SDMA;
	case AMD_IP_BLOCK_TYPE_MES: return NMX_BLK_MES;
	case AMD_IP_BLOCK_TYPE_UVD:
	case AMD_IP_BLOCK_TYPE_VCE:
	case AMD_IP_BLOCK_TYPE_VCN:
	case AMD_IP_BLOCK_TYPE_JPEG: return NMX_BLK_MEDIA;
	case AMD_IP_BLOCK_TYPE_VPE: return NMX_BLK_VPE;
	case AMD_IP_BLOCK_TYPE_UMSCH_MM: return NMX_BLK_UMSCH;
	case AMD_IP_BLOCK_TYPE_ISP: return NMX_BLK_ISP;
	case AMD_IP_BLOCK_TYPE_DCE: return NMX_BLK_DISPLAY;
	default: return NMX_BLK_OTHER;
	}
}

static struct nmx_shadow *shadow_of(struct amdgpu_ip_block *b)
{
	return container_of(b->version, struct nmx_shadow, ver);
}

static enum nmx_safe_res res_of(struct nmx_safe_ctx *c, int r)
{
	if (r == 0)
		return NMX_SAFE_OK;
	/* the wait inside the block that ended it, when there was one; else the block's own error */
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

static int w_early_init(struct amdgpu_ip_block *b)
{
	struct nmx_shadow *s = shadow_of(b);
	int r;

	/* -ENOENT is amdgpu's own "this block is absent": it marks the block invalid and never inits it */
	if (!nmx_safe_block_enabled(&s->dev->ctx, s->kind)) {
		dev_info(b->adev->dev, "safe attach: %s left off\n", s->orig->name);
		nmx_safe_stage_absent(&s->dev->ctx, nmx_safe_block_stage(s->kind));
		return -ENOENT;
	}
	if (s->orig->early_init == NULL)
		return 0;
	r = s->orig->early_init(b);
	if (r == -ENOENT)       /* amdgpu says the block is absent (amdgpu.dpm=0 and the like): nothing to wait for */
		nmx_safe_stage_absent(&s->dev->ctx, nmx_safe_block_stage(s->kind));
	else if (r != 0)
		nmx_safe_note_fail(&s->dev->ctx, nmx_safe_block_stage(s->kind), "early_init", res_of(&s->dev->ctx, r));
	return r;
}

static int w_sw_init(struct amdgpu_ip_block *b)
{
	struct nmx_shadow *s = shadow_of(b);
	int r;

	if (s->dev->ctx.failed)
		return nmx_safe_errno(NMX_SAFE_EABORT);
	r = s->orig->sw_init(b);
	if (r)
		nmx_safe_note_fail(&s->dev->ctx, nmx_safe_block_stage(s->kind), "sw_init", res_of(&s->dev->ctx, r));
	return r;
}

static int w_hw_init(struct amdgpu_ip_block *b)
{
	struct nmx_shadow *s = shadow_of(b);
	struct nmx_safe_ctx *c = &s->dev->ctx;
	enum nmx_safe_res g;
	int r;

	g = nmx_safe_stage_begin(c, nmx_safe_block_stage(s->kind), "hw_init");
	if (g != NMX_SAFE_OK)
		return nmx_safe_errno(g);
	r = s->orig->hw_init(b);
	g = nmx_safe_stage_end(c, res_of(c, r));
	if (r == 0 && g != NMX_SAFE_OK)
		r = nmx_safe_errno(g);  /* returned after its budget was spent: the GPU is not trusted past here */
	return r;
}

static int w_late_init(struct amdgpu_ip_block *b)
{
	struct nmx_shadow *s = shadow_of(b);
	struct nmx_safe_ctx *c = &s->dev->ctx;
	enum nmx_safe_res g;
	int r;

	g = nmx_safe_stage_begin(c, NMX_ST_LATE, s->orig->name);
	if (g != NMX_SAFE_OK)
		return nmx_safe_errno(g);
	r = s->orig->late_init(b);
	nmx_safe_stage_end(c, res_of(c, r));
	if (r == 0 && s->kind == NMX_BLK_SMU && nmx_safe_pin_clocks(c)) {
		/* no display block: power management sees no display while the firmware console is scanned out, and
		   would switch memory clocks outside vblank (flicker, black flashes); hold the highest level instead */
		int p = amdgpu_dpm_force_performance_level(b->adev, AMD_DPM_FORCED_LEVEL_HIGH);

		dev_info(b->adev->dev, "safe attach: clocks held at the highest level for the console (%d)\n", p);
	}
	return r;
}

/*
 * After a failed safe attach the SMU's teardown is skipped while the console is on this GPU: smu_hw_fini disables
 * the power-management features the firmware enabled at boot, and with them, possibly, the display clocks the
 * firmware framebuffer is being scanned out with. Left alone, the PMFW keeps running as the GOP set it up. The
 * other blocks tear down as amdgpu does (their waits are bounded and their fences were released).
 */
static void begin_teardown(struct nmx_safe_dev *d)
{
	if (!d->lock_ready || d->teardown)
		return;
	mutex_lock(&d->release_lock);       /* waits out a fence release in progress */
	d->teardown = true;
	mutex_unlock(&d->release_lock);
}

static int w_hw_fini(struct amdgpu_ip_block *b)
{
	struct nmx_shadow *s = shadow_of(b);
	struct nmx_safe_ctx *c = &s->dev->ctx;

	begin_teardown(s->dev);
	if (nmx_safe_skip_fini(c, s->kind)) {
		dev_warn(b->adev->dev, "safe attach: %s teardown skipped so the firmware's display keeps %s\n",
			 s->orig->name, s->kind == NMX_BLK_GMC ? "its memory path" : "its clocks");
		return 0;
	}
	return s->orig->hw_fini(b);
}

static int w_sw_fini(struct amdgpu_ip_block *b)
{
	struct nmx_shadow *s = shadow_of(b);

	begin_teardown(s->dev);
	return s->orig->sw_fini(b);
}

static int wrap_blocks(struct nmx_safe_dev *d)
{
	struct amdgpu_device *adev = d->adev;
	int i;

	for (i = 0; i < adev->num_ip_blocks; i++) {
		struct amdgpu_ip_block *b = &adev->ip_blocks[i];
		struct nmx_shadow *s;

		if (b->version == NULL || b->version->funcs == NULL)
			continue;
		/*
		 * One shadow per block for the device's life: amdgpu keeps the version pointer until the device is
		 * freed, and the port attaches each GPU once per boot, so this is a bounded, one-time allocation.
		 */
		s = kzalloc(sizeof(*s), GFP_KERNEL);
		if (s == NULL)
			return -ENOMEM;
		memcpy((void *)&s->ver, b->version, sizeof(s->ver));
		s->orig = b->version->funcs;
		s->funcs = *s->orig;
		s->dev = d;
		s->kind = kind_of(b->version->type);
		s->funcs.early_init = w_early_init;
		if (s->orig->sw_init)
			s->funcs.sw_init = w_sw_init;
		if (s->orig->hw_init)
			s->funcs.hw_init = w_hw_init;
		if (s->orig->late_init)
			s->funcs.late_init = w_late_init;
		if (s->orig->hw_fini)
			s->funcs.hw_fini = w_hw_fini;
		if (s->orig->sw_fini)
			s->funcs.sw_fini = w_sw_fini;
		*(const struct amd_ip_funcs **)&s->ver.funcs = &s->funcs;
		b->version = &s->ver;
	}
	return 0;
}

/* ---- entry points from amdgpu ----------------------------------------------------------------------------------- */
static enum nmx_amd_family family_of(uint32_t gc, bool apu)
{
	if (IP_VERSION_MAJ(gc) == 9 && apu)
		return NMX_FAM_GFX9_APU;
	if (IP_VERSION_MAJ(gc) == 12)
		return NMX_FAM_GFX12;
	if (IP_VERSION_MAJ(gc) == 11)
		return NMX_FAM_GFX11;
	if (IP_VERSION_MAJ(gc) == 10 && IP_VERSION_MIN(gc) == 3)
		return NMX_FAM_GFX103;
	return 0;
}

/* GCN 1-3: amdgpu names every firmware image after the asic_type (gfx_v6/v7/v8_0 init_microcode) */
static enum nmx_amd_family legacy_family(struct amdgpu_device *adev, const char **fw)
{
	switch (adev->asic_type) {
	case CHIP_TAHITI: *fw = "tahiti"; return NMX_FAM_GFX6;
	case CHIP_PITCAIRN: *fw = "pitcairn"; return NMX_FAM_GFX6;
	case CHIP_VERDE: *fw = "verde"; return NMX_FAM_GFX6;
	case CHIP_OLAND: *fw = "oland"; return NMX_FAM_GFX6;
	case CHIP_HAINAN: *fw = "hainan"; return NMX_FAM_GFX6;
	case CHIP_BONAIRE: *fw = "bonaire"; return NMX_FAM_GFX7;
	case CHIP_HAWAII: *fw = "hawaii"; return NMX_FAM_GFX7;
	case CHIP_KAVERI: *fw = "kaveri"; return NMX_FAM_GFX7;
	case CHIP_KABINI: *fw = "kabini"; return NMX_FAM_GFX7;
	case CHIP_MULLINS: *fw = "mullins"; return NMX_FAM_GFX7;
	case CHIP_TOPAZ: *fw = "topaz"; return NMX_FAM_GFX8;
	case CHIP_TONGA: *fw = "tonga"; return NMX_FAM_GFX8;
	case CHIP_FIJI: *fw = "fiji"; return NMX_FAM_GFX8;
	case CHIP_CARRIZO: *fw = "carrizo"; return NMX_FAM_GFX8;
	case CHIP_STONEY: *fw = "stoney"; return NMX_FAM_GFX8;
	case CHIP_POLARIS10: *fw = "polaris10"; return NMX_FAM_GFX8;
	case CHIP_POLARIS11: *fw = "polaris11"; return NMX_FAM_GFX8;
	case CHIP_POLARIS12: *fw = "polaris12"; return NMX_FAM_GFX8;
	case CHIP_VEGAM: *fw = "vegam"; return NMX_FAM_GFX8;
	default: *fw = NULL; return 0;
	}
}

static struct nmx_amd_chip chip_from_discovery(struct amdgpu_device *adev)
{
	struct nmx_amd_chip c;
	enum nmx_amd_family lf;
	const char *fw;
	uint32_t v;

	if (!nmx_amd_chip_for(adev->pdev->device, adev->pdev->revision, &c)) {
		memset(&c, 0, sizeof(c));
		c.device = c.device_last = adev->pdev->device;
		c.rev = adev->pdev->revision;
		c.name = "unknown AMD GPU";
		c.codename = "?";
		c.gfx_target = "?";
		c.supported = true;     /* a part of a known family the table does not list yet: the firmware check decides */
	}
	c.apu = (adev->flags & AMD_IS_APU) != 0;
	lf = legacy_family(adev, &fw);
	if (lf != 0) {
		/* no IP discovery before GC 9: amdgpu's asic_type is the truth, and it names the firmware */
		c.family = lf;
		c.fw_name = fw;
		return c;
	}
	/* the card's own discovery table wins over ours: amdgpu picks firmware names from these */
	c.family = family_of(amdgpu_ip_version(adev, GC_HWIP, 0), c.apu);
#define TAKE(f, hw) do { v = amdgpu_ip_version(adev, hw, 0); if (v) { c.f.major = IP_VERSION_MAJ(v); \
	c.f.minor = IP_VERSION_MIN(v); c.f.rev = IP_VERSION_REV(v); } } while (0)
	TAKE(gc, GC_HWIP);
	TAKE(mp0, MP0_HWIP);
	TAKE(mp1, MP1_HWIP);
	TAKE(sdma, SDMA0_HWIP);
	TAKE(dcn, DCE_HWIP);
#undef TAKE
	/* Raven2/Dali/Pollock: soc15 tells them by the internal revision, after discovery; ask NBIO for it now */
	if (adev->asic_type == CHIP_RAVEN && adev->nbio.funcs && adev->nbio.funcs->get_rev_id)
		nmx_amd_chip_apply_rev(&c, adev->nbio.funcs->get_rev_id(adev));
	return c;
}

/* a register by IP, base index and offset, as SOC15_REG_OFFSET computes it */
static uint32_t soc15(struct amdgpu_device *adev, int hwip, int base_idx, uint32_t off)
{
	return adev->reg_offset[hwip][0][base_idx] + off;
}

/*
 * The preflight's registers for each family, from the amdgpu register headers. C2PMSG_35/81 are 0x63/0x91 in every
 * MP0 header (mp_11_0, mp_11_5_0, mp_13_0_0, mp_13_0_4, mp_13_0_5, mp_14_0_2); only MP0 13.0.4 puts them at base
 * index 1. MMMC_VM_FB_LOCATION_BASE/TOP follow amdgpu's own mmhub choice (gmc_v10/v11/v12 set_mmhub_funcs):
 * mmhub_v2_0 0x086c (idx 0), mmhub_v2_3 (2.3.0, 2.4.x) 0x08ec (1), mmhub_v3_0 0x08ec (0), mmhub_v3_0_1 0x08ec (1),
 * mmhub_v3_0_2 0x086c (0), mmhub_v3_3 0x09ec (1), mmhub_v4_1_0 0x0554 (0); TOP is BASE + 1 in each.
 */
static bool preflight_regs(struct amdgpu_device *adev, const struct nmx_amd_chip *chip, struct nmx_safe_regs *r)
{
	const uint32_t mp0 = amdgpu_ip_version(adev, MP0_HWIP, 0);
	const uint32_t mm = amdgpu_ip_version(adev, MMHUB_HWIP, 0);
	const int mp0_idx = mp0 == IP_VERSION(13, 0, 4) ? 1 : 0;
	uint32_t fb;
	int idx;

	memset(r, 0, sizeof(*r));
	if (!nmx_amd_has_psp(chip)) {
		/* SI/CIK/VI: mmCONFIG_MEMSIZE, 0x150A in bif_3_0 (SI), bif_4_1 (CIK) and bif_5_0 (VI); not SOC15-based */
		r->config_memsize = 0x150A;
		return true;
	}
	if (chip->family == NMX_FAM_GFX9_APU) {
		/* gmc_v9_0 drives every GC 9 APU's MMHUB with mmhub_v1_0 (mmMC_VM_FB_LOCATION_BASE 0x082c, idx 0),
		   whatever version its discovery reports; MP0 10.0 / 12.0 keep C2PMSG_35/81 at 0x63/0x91, idx 0 */
		r->mp0_c2pmsg_35 = soc15(adev, MP0_HWIP, 0, 0x0063);
		r->mp0_c2pmsg_81 = soc15(adev, MP0_HWIP, 0, 0x0091);
		r->mmhub_fb_base = soc15(adev, MMHUB_HWIP, 0, 0x082c);
		r->mmhub_fb_top = soc15(adev, MMHUB_HWIP, 0, 0x082d);
		return true;
	}
	switch (mm) {
	case IP_VERSION(2, 3, 0): case IP_VERSION(2, 4, 0): case IP_VERSION(2, 4, 1): fb = 0x08ec; idx = 1; break;
	case IP_VERSION(3, 0, 1): fb = 0x08ec; idx = 1; break;
	case IP_VERSION(3, 0, 2): fb = 0x086c; idx = 0; break;
	case IP_VERSION(3, 3, 0): case IP_VERSION(3, 3, 1): fb = 0x09ec; idx = 1; break;
	case IP_VERSION(4, 1, 0): fb = 0x0554; idx = 0; break;
	default:
		if (IP_VERSION_MAJ(mm) == 2) { fb = 0x086c; idx = 0; break; }
		if (IP_VERSION_MAJ(mm) == 3) { fb = 0x08ec; idx = 0; break; }
		return false;
	}
	r->mp0_c2pmsg_35 = soc15(adev, MP0_HWIP, mp0_idx, 0x0063);
	r->mp0_c2pmsg_81 = soc15(adev, MP0_HWIP, mp0_idx, 0x0091);
	r->mmhub_fb_base = soc15(adev, MMHUB_HWIP, idx, fb);
	r->mmhub_fb_top = soc15(adev, MMHUB_HWIP, idx, fb + 1);
	return true;
}

/* in amdgpu_device_ip_early_init, after IP discovery and before any block's early_init */
int nmx_amdgpu_safe_early(struct amdgpu_device *adev)
{
	struct nmx_amd_chip chip;
	struct nmx_safe_regs regs;
	struct nmx_safe_dev *d = dev_of(adev);
	struct nmx_safe_hal hal = { adev, hal_rreg, hal_now_us, hal_delay_us, hal_record, hal_halt, hal_on_abort,
				    hal_fw_exists };
	int i;

	if (d == NULL) {
		for (i = 0; i < NMX_SAFE_DEVS && g_devs[i].adev != NULL; i++)
			;
		if (i == NMX_SAFE_DEVS) {
			dev_warn(adev->dev, "safe attach: no free record; this device runs with bounded waits only\n");
			return 0;
		}
		d = &g_devs[i];
		d->adev = adev;
	}
	nmx_safe_init(&d->ctx, &hal, &g_policy);
	if (!d->lock_ready) {
		mutex_init(&d->release_lock);
		d->lock_ready = true;
	}
	d->teardown = false;
	d->attaching = true;
	chip = chip_from_discovery(adev);
	if (chip.family == 0) {
		d->ctx.active = false;  /* Vega and RDNA 1 discrete: bounded waits and the reset decision only */
		return 0;
	}
	d->ctx.has_mes = nmx_amd_has_mes(&chip);
	d->ctx.has_psp = nmx_amd_has_psp(&chip);
	d->ctx.apu = chip.apu;
	dev_info(adev->dev, "safe attach: %s (%s, %s), GC %u.%u.%u, PSP %u.%u.%u, SMU %u.%u.%u\n", chip.name,
		 chip.codename, chip.gfx_target, chip.gc.major, chip.gc.minor, chip.gc.rev, chip.mp0.major,
		 chip.mp0.minor, chip.mp0.rev, chip.mp1.major, chip.mp1.minor, chip.mp1.rev);

	INIT_DELAYED_WORK(&d->wd, watch);
	d->wd_stop = false;
	d->wd_on = true;
	schedule_delayed_work(&d->wd, msecs_to_jiffies(NMX_SAFE_WATCH_MS));

	if (!preflight_regs(adev, &chip, &regs)) {
		dev_warn(adev->dev, "safe attach: no preflight registers for MMHUB %08x; ladder only\n",
			 amdgpu_ip_version(adev, MMHUB_HWIP, 0));
		/* nothing read, nothing written: the stage closes so the ladder's prerequisites still hold */
		if (nmx_safe_stage_begin(&d->ctx, NMX_ST_PREFLIGHT, "no-registers") == NMX_SAFE_OK)
			nmx_safe_stage_end(&d->ctx, NMX_SAFE_OK);
		goto check;
	}
	/* amdgpu's own bootloader wait is ten retries of usec_timeout; the preflight allows one */
	nmx_safe_preflight(&d->ctx, &regs, (uint32_t)adev->usec_timeout);
	dev_info(adev->dev, "safe attach: boot state %s\n", nmx_safe_boot_name(d->ctx.boot));
	if (d->ctx.failed)
		return nmx_safe_errno(d->ctx.fail_res);
check:
	if (nmx_safe_check_firmware(&d->ctx, &chip) != NMX_SAFE_OK)
		return nmx_safe_errno(d->ctx.fail_res);
	return wrap_blocks(d);
}

/* amdgpu_device_init, where soc24_need_reset_on_init said the sOS is alive: 0 lets amdgpu reset */
int nmx_amdgpu_safe_reset_gate(struct amdgpu_device *adev)
{
	struct nmx_safe_dev *d = dev_of(adev);
	enum nmx_reset_method m;

	if (d == NULL)
		return 0;
	/* the method amdgpu_asic_reset will use (amdgpu_reset_method is auto here): soc15 picks mode 2 on Renoir */
	switch (amdgpu_asic_reset_method(adev)) {
	case AMD_RESET_METHOD_MODE2: m = NMX_RESET_MODE2; break;
	case AMD_RESET_METHOD_MODE1: m = NMX_RESET_MODE1; break;
	case AMD_RESET_METHOD_BACO: m = NMX_RESET_BACO; break;
	case AMD_RESET_METHOD_PCI:
	case AMD_RESET_METHOD_LEGACY: m = NMX_RESET_PCI; break;
	default: m = NMX_RESET_OTHER; break;
	}
	return nmx_safe_errno(nmx_safe_reset_gate(&d->ctx, m));
}

void nmx_amdgpu_safe_reset_done(struct amdgpu_device *adev, int r)
{
	struct nmx_safe_dev *d = dev_of(adev);

	if (d != NULL && d->ctx.stage == NMX_ST_RESET_GATE)
		nmx_safe_stage_end(&d->ctx, res_of(&d->ctx, r));
}

/* psp_wait_for's body: amdgpu's semantics, bounded (see nmx_safe_poll) */
int nmx_amdgpu_safe_psp_wait(struct amdgpu_device *adev, uint32_t reg, uint32_t val, uint32_t mask, bool changed)
{
	struct nmx_safe_dev *d = dev_of(adev);

	if (d == NULL) {
		/* a device past NMX_SAFE_DEVS: one shared context, kept off the stack (the ctx holds a firmware list) */
		static struct nmx_safe_ctx shared;
		struct nmx_safe_hal hal = { adev, hal_rreg, hal_now_us, hal_delay_us, hal_record, NULL, NULL, NULL };

		nmx_safe_init(&shared, &hal, &g_policy);
		shared.active = false;
		return nmx_safe_errno(nmx_safe_poll(&shared, reg, val, mask, changed, (uint32_t)adev->usec_timeout, NULL));
	}
	return nmx_safe_errno(nmx_safe_poll(&d->ctx, reg, val, mask, changed, (uint32_t)adev->usec_timeout, NULL));
}

/* __smu_cmn_poll_stat's body: the first nonzero response, 0 when none came (usec_timeout x 20, as upstream) */
uint32_t nmx_amdgpu_safe_smu_poll(struct amdgpu_device *adev, uint32_t reg)
{
	struct nmx_safe_dev *d = dev_of(adev);

	if (d == NULL) {
		static struct nmx_safe_ctx shared;
		struct nmx_safe_hal hal = { adev, hal_rreg, hal_now_us, hal_delay_us, hal_record, NULL, NULL, NULL };

		nmx_safe_init(&shared, &hal, &g_policy);
		shared.active = false;
		return nmx_safe_poll_nonzero(&shared, reg, (uint32_t)(adev->usec_timeout * 20));
	}
	return nmx_safe_poll_nonzero(&d->ctx, reg, (uint32_t)(adev->usec_timeout * 20));
}
