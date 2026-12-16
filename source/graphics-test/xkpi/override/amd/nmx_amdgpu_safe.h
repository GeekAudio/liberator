/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 (ported portions: MIT, see THIRD_PARTY.md) */
/*
 * Safe attach for AMD GPUs (RDNA 4 first): the part of the port that decides whether, and how far, amdgpu may bring
 * a card up, and that turns every firmware wait into a bounded one.
 *
 * This file and nmx_amdgpu_safe.c are portable C. They build into the kext (through LinuxKPI, from
 * nmx_amdgpu_safe_glue.c) and on a host against the simulated device in tests/rdna4-sim, so every guard here is
 * exercised offline. Nothing in them touches amdgpu structures; the glue maps amdgpu onto the hooks below.
 *
 * What the guards are for (each one has a test arm in tests/rdna4-sim that fails without it):
 *   - every mailbox wait ends: by its own deadline, by an iteration cap when the clock does not move, by the stage's
 *     time budget, or at once when the device reads as gone (all ones) or the firmware answers with an error;
 *   - a card that was already brought up this boot (PSP sign of life set) is not reset while the firmware
 *     framebuffer the Mac is drawing on lives on it; amdgpu would issue a mode 1 reset there and blank the screen;
 *   - blocks come up in amdgpu's order (common, GMC, IH, PSP, SMU, GFX, SDMA, MES), never ahead of the ones they
 *     need, and the first failure stops the ladder;
 *   - firmware is checked to be present before any register is written;
 *   - the step that failed is recorded in one line, which the kext keeps in NVRAM for the next start.
 *
 * Interfaces and register meanings follow AMD's Linux amdgpu driver (psp_v14_0.c, smu_cmn.c, soc24.c,
 * amdgpu_device.c and the mp_14_0_2 register headers, all MIT licensed). See THIRD_PARTY.md for credits.
 */
#ifndef NMX_AMDGPU_SAFE_H
#define NMX_AMDGPU_SAFE_H

#ifdef NMX_SAFE_HOST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#else
#include <linux/types.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- results ---------------------------------------------------------------------------------------------------- */
enum nmx_safe_res {
	NMX_SAFE_OK = 0,
	NMX_SAFE_ETIME,         /* the wait reached its deadline */
	NMX_SAFE_EDEAD,         /* the device reads all ones: it fell off the bus or was never powered */
	NMX_SAFE_ENAK,          /* the firmware answered, with an error status */
	NMX_SAFE_EABORT,        /* the stage ran past its time budget, or an earlier stage failed */
	NMX_SAFE_ENOFW,         /* a firmware file the chip needs is not installed */
	NMX_SAFE_EREFUSED,      /* the policy refused the step (a reset under the live console, a display block) */
	NMX_SAFE_EORDER,        /* a block was started before the blocks it depends on */
	NMX_SAFE_EFAIL,         /* the block itself returned an error */
	NMX_SAFE_RES_COUNT
};
const char *nmx_safe_res_name(enum nmx_safe_res r);

/* ---- the ladder ------------------------------------------------------------------------------------------------- */
/*
 * Stages in amdgpu's hardware order for SOC24 (amdgpu_device_ip_init: common and GMC during sw init, IH in phase 1,
 * PSP in fw_loading, then SMU, GFX, SDMA, the media blocks and MES in phase 2 in discovery order). Cobalt64 and
 * mac-amdgpu list MES before GFX; amdgpu reaches the same point because gfx_v12_0's hw_init brings up the MES KIQ
 * pipe itself (amdgpu_mes_kiq_hw_init) and the MES block later maps the scheduler pipe, so amdgpu's order is kept.
 */
enum nmx_stage {
	NMX_ST_NONE = 0,
	NMX_ST_PREFLIGHT,       /* read-only: is the device alive, posted, and in which boot state */
	NMX_ST_FIRMWARE,        /* every firmware file present, before any write */
	NMX_ST_RESET_GATE,      /* amdgpu's reset on init, allowed or refused */
	NMX_ST_COMMON,
	NMX_ST_GMC,
	NMX_ST_IH,
	NMX_ST_PSP,
	NMX_ST_SMU,
	NMX_ST_GFX,
	NMX_ST_SDMA,
	NMX_ST_MES,
	NMX_ST_OPTIONAL,        /* VCN, JPEG, VPE, UMSCH, ISP: skipped by safe attach */
	NMX_ST_DISPLAY,         /* DCN: never at boot below handover level */
	NMX_ST_LATE,
	NMX_ST_DONE,
	NMX_ST_COUNT
};
const char *nmx_safe_stage_name(enum nmx_stage s);

/* the block kinds the glue maps amdgpu's AMD_IP_BLOCK_TYPE_* onto */
enum nmx_block {
	NMX_BLK_COMMON, NMX_BLK_GMC, NMX_BLK_IH, NMX_BLK_PSP, NMX_BLK_SMU, NMX_BLK_GFX, NMX_BLK_SDMA, NMX_BLK_MES,
	NMX_BLK_MEDIA,          /* UVD, VCE, VCN, JPEG */
	NMX_BLK_VPE, NMX_BLK_UMSCH, NMX_BLK_ISP,
	NMX_BLK_DISPLAY,        /* DCE/DCN */
	NMX_BLK_OTHER
};
enum nmx_stage nmx_safe_block_stage(enum nmx_block b);

/* ---- the hardware and the outside world, as the core sees them --------------------------------------------------- */
struct nmx_safe_hal {
	void *cookie;
	uint32_t (*rreg)(void *cookie, uint32_t dword);         /* MMIO read, register index in dwords */
	uint64_t (*now_us)(void *cookie);                        /* monotonic microseconds */
	void (*delay_us)(void *cookie, uint32_t us);             /* busy or sleeping delay */
	void (*record)(void *cookie, const char *line);          /* the failure line: log and NVRAM */
	void (*halt)(void *cookie);                              /* stop the GPU's DMA before anything is released */
	void (*on_abort)(void *cookie);                          /* release waiters the core cannot see (fences) */
	bool (*fw_exists)(void *cookie, const char *name);       /* "amdgpu/psp_14_0_3_sos.bin" is installed */
};

/* where the console the Mac booted with is, as the kext found it */
enum nmx_console {
	NMX_CONSOLE_ELSEWHERE = 0,
	NMX_CONSOLE_ON_GPU = 1,
	NMX_CONSOLE_UNKNOWN = 2,    /* no window readable: treated as on this GPU */
};

struct nmx_safe_policy {
	enum nmx_console console;
	int level;                  /* the opt-in level: 2 renders and keeps the firmware screen, 3 takes the screen */
	bool skip_optional;         /* leave media/VPE/UMSCH/ISP blocks off (safe attach default) */
	bool allow_reset;           /* reset a provisioned card even under the console (level 3 sets it) */
	bool allow_native;          /* attach even to an ID Apple's own driver runs (nmxamd_native=1, testing only) */
	uint16_t registry_device;   /* the device-id the registry shows (OpenCore/WhateverGreen may spoof it); 0 = none */
};

/* how amdgpu would reset the card on init (amdgpu_asic_reset_method), for the reset gate */
enum nmx_reset_method {
	NMX_RESET_MODE1 = 0,        /* whole chip, display engine included */
	NMX_RESET_MODE2,            /* GFX only (Renoir-class APUs): the display engine keeps scanning out */
	NMX_RESET_BACO,             /* bus active, chip off: the display goes dark */
	NMX_RESET_PCI,              /* PCI config / legacy reset: whole chip */
	NMX_RESET_SOFT,             /* soft reset of the engines only */
	NMX_RESET_OTHER,            /* anything else: treated as whole-chip */
};

/* the card's state before the driver writes anything (tinygrad AM's three states, plus the failure readings) */
enum nmx_boot_state {
	NMX_BOOT_UNKNOWN = 0,
	NMX_BOOT_DEAD,              /* MMIO reads all ones */
	NMX_BOOT_UNPOSTED,          /* the memory controller's frame buffer window was never set: no VBIOS/GOP post */
	NMX_BOOT_COLD,              /* bootloader ready, no PSP sign of life: the normal state after the GOP */
	NMX_BOOT_BL_BUSY,           /* bootloader not ready yet (amdgpu waits for it) */
	NMX_BOOT_PROVISIONED,       /* PSP sign of life already set: some driver ran this boot; amdgpu resets */
	NMX_BOOT_APU,               /* an APU: the platform firmware runs its PSP/SMU (amdgpu still resets Renoir-class
				       APUs on init, with a GFX-only mode 2 reset: soc15_need_reset_on_init) */
};
const char *nmx_safe_boot_name(enum nmx_boot_state b);

/* register indices (dwords) the preflight reads; the glue fills them from IP discovery, the simulator directly */
struct nmx_safe_regs {
	uint32_t mp0_c2pmsg_35;     /* PSP bootloader command/status, bit 31 = ready */
	uint32_t mp0_c2pmsg_81;     /* PSP sOS sign of life, nonzero = alive */
	uint32_t mmhub_fb_base;     /* MMMC_VM_FB_LOCATION_BASE */
	uint32_t mmhub_fb_top;      /* MMMC_VM_FB_LOCATION_TOP */
	uint32_t config_memsize;    /* CONFIG_MEMSIZE (SI/CIK/VI: no PSP): nonzero once the VBIOS posted the card */
};

/* firmware lists (see nmx_amd_firmware_for); one lives in each ctx so no list sits on a kernel stack */
#define NMX_FW_MAX 16
#define NMX_FW_NAME 48
#define NMX_FW_ALT 120     /* room for three candidates */
struct nmx_fw_list {
	int n;
	char name[NMX_FW_MAX][NMX_FW_NAME];
	char alt[NMX_FW_MAX][NMX_FW_ALT];
};
#define NMX_SAFE_LINE 192

struct nmx_safe_ctx {
	struct nmx_safe_hal hal;
	struct nmx_safe_policy policy;
	enum nmx_boot_state boot;
	enum nmx_stage stage;               /* the stage running now */
	const char *step;                   /* what inside it */
	uint64_t stage_start_us;
	uint64_t stage_budget_us;
	uint32_t done_mask;                 /* 1 << stage for every stage that completed */
	volatile int aborted;               /* set by a budget overrun or a failure; every wait checks it */
	volatile int recorded;              /* the first failure line was written */
	bool active;                        /* the ladder and firmware check run (a supported chip); polls are always bounded */
	bool has_mes;                       /* GC 11 and 12 have the MES block; GC 10.3 has none (KIQ on GFX) */
	bool apu;                           /* an APU: no reset on init, PSP/SMU owned by the platform firmware */
	bool has_psp;                       /* SI/CIK/VI have none: the preflight reads CONFIG_MEMSIZE, SMU follows IH */
	bool runtime;                       /* the attach finished: waits no longer latch a dead device, no ladder gating */
	bool failed;
	enum nmx_safe_res fail_res;
	enum nmx_stage fail_stage;
	enum nmx_safe_res last_res;         /* the last wait that did not succeed: its register and value go in the line */
	uint32_t last_reg, last_val;
	uint32_t polls_ended_early;         /* waits ended by EDEAD/ENAK/EABORT (for the log) */
	char line[NMX_SAFE_LINE];
	struct nmx_fw_list fw;              /* the firmware check's list */
};

void nmx_safe_init(struct nmx_safe_ctx *c, const struct nmx_safe_hal *hal, const struct nmx_safe_policy *p);

/* stage bracket: begin refuses (and records) a stage after a failure or ahead of its prerequisites */
enum nmx_safe_res nmx_safe_stage_begin(struct nmx_safe_ctx *c, enum nmx_stage s, const char *step);
/* end with the block's own result; a failure records the line and stops every later stage */
enum nmx_safe_res nmx_safe_stage_end(struct nmx_safe_ctx *c, enum nmx_safe_res r);
/* a failure outside a hardware stage (sw_init, early_init, the reset itself): recorded, and the ladder stops */
void nmx_safe_note_fail(struct nmx_safe_ctx *c, enum nmx_stage s, const char *step, enum nmx_safe_res r);
/* a block amdgpu reported absent (early_init -ENOENT, e.g. no SMC block with amdgpu.dpm=0): its stage counts as done
   so the stages after it are not refused as out of order */
void nmx_safe_stage_absent(struct nmx_safe_ctx *c, enum nmx_stage s);
/* the failure as amdgpu callers want it: a negative errno */
int nmx_safe_errno(enum nmx_safe_res r);
/* whether the block of this kind runs at all under the policy (false = report it absent to amdgpu) */
bool nmx_safe_block_enabled(const struct nmx_safe_ctx *c, enum nmx_block b);

/*
 * The budget check. Called from every poll iteration and from the kext's watchdog: when the running stage has used
 * its budget, abort is set, on_abort releases fence waiters, and the line is recorded. Returns true when aborted.
 */
bool nmx_safe_tick(struct nmx_safe_ctx *c);

/*
 * amdgpu's psp_wait_for, bounded: wait until (reg & mask) == want, or until reg != want when check_changed.
 * timeout_us is amdgpu's usec_timeout; it is applied as wall time AND as an iteration cap (4 x timeout_us
 * iterations), so a clock that does not move still ends the wait. All-ones reads three times in a row end the wait
 * as EDEAD before they can satisfy a mask (all ones has every ready bit set). When the mask covers the PSP status
 * field (bits 15:0) and the ready flag (bit 31), a response with the flag set and a nonzero status is a NAK and
 * returns at once instead of running out the timeout. *out (may be NULL) receives the last value read.
 */
enum nmx_safe_res nmx_safe_poll(struct nmx_safe_ctx *c, uint32_t reg, uint32_t want, uint32_t mask,
				bool check_changed, uint32_t timeout_us, uint32_t *out);

/* smu_cmn's __smu_cmn_poll_stat, bounded the same way: returns the first nonzero response, or 0 (no response) */
uint32_t nmx_safe_poll_nonzero(struct nmx_safe_ctx *c, uint32_t reg, uint32_t timeout_us);

/*
 * The preflight: read-only. Classifies the boot state from the PSP and memory controller registers, waiting at
 * most bl_wait_us for a busy bootloader. Ported from Cobalt64's PspLoader::preflight (MIT) and the sOS check of
 * psp_v14_0_is_sos_alive / soc24_need_reset_on_init.
 */
enum nmx_boot_state nmx_safe_preflight(struct nmx_safe_ctx *c, const struct nmx_safe_regs *r, uint32_t bl_wait_us);

/*
 * amdgpu's reset on init (need_reset_on_init: the sOS is alive, the SMC runs, or always on Renoir-class APUs), judged
 * by the method amdgpu would use. A GFX-only mode 2 or a soft reset leaves the display engine alone and is allowed;
 * a mode 1, BACO or PCI reset blanks the screen and is allowed only when the console is elsewhere, or allow_reset.
 */
enum nmx_safe_res nmx_safe_reset_gate(struct nmx_safe_ctx *c, enum nmx_reset_method m);

/* the attach is over: on success the ctx turns to runtime use (resume, recovery); on failure it stays failed */
void nmx_safe_attach_done(struct nmx_safe_ctx *c, bool ok);

/* level 2 with the console on this GPU and its display block off: amdgpu's power management sees no display and may
   switch memory clocks mid-scanout, so the glue pins clocks after SMU late init */
bool nmx_safe_pin_clocks(const struct nmx_safe_ctx *c);

/* after a failed attach with the console on this GPU, these blocks' teardown is skipped: SMU (disables the display
   clocks' DPM) and GMC (turns off the MMHUB TLB and VM the display hub reads the scanout through) */
bool nmx_safe_skip_fini(const struct nmx_safe_ctx *c, enum nmx_block b);

/* ---- chips, IP versions and firmware ---------------------------------------------------------------------------- */
struct nmx_ipver { uint8_t major, minor, rev; };

enum nmx_amd_family {
	NMX_FAM_GFX6 = 1,           /* GCN 1, Southern Islands: Tahiti, Pitcairn, Verde, Oland, Hainan (no PSP, no IP discovery) */
	NMX_FAM_GFX7,               /* GCN 2, Sea Islands: Bonaire, Hawaii; Kaveri, Kabini, Mullins APUs */
	NMX_FAM_GFX8,               /* GCN 3/4, Volcanic Islands: Topaz, Tonga, Fiji, Polaris, Vega M; Carrizo, Stoney APUs */
	NMX_FAM_GFX9_APU,           /* Vega APUs: Raven, Picasso, Raven2 (GC 9.1/9.2.2), Renoir, Lucienne, Cezanne, Barcelo (GC 9.3) */
	NMX_FAM_GFX103,             /* RDNA 2: Navi 21-24, the Van Gogh, Rembrandt, Raphael and Mendocino APUs */
	NMX_FAM_GFX11,              /* RDNA 3 / 3.5: Navi 31-33, the Phoenix and Strix APUs */
	NMX_FAM_GFX12,              /* RDNA 4: Navi 44/48 */
};

struct nmx_amd_chip {
	uint16_t device, device_last;   /* a range of PCI device IDs (device_last == device for one ID) */
	uint8_t rev;                /* 0xFF = any revision */
	const char *name;
	const char *codename;       /* Navi 48 */
	const char *gfx_target;     /* gfx1201 (the LLVM/RADV target) */
	enum nmx_amd_family family;
	bool apu;
	const char *fw_name;        /* GCN 1-3: amdgpu's chip name for firmware ("tahiti", "polaris12"); NULL otherwise */
	struct nmx_ipver gc, mp0, mp1, sdma, dcn;
	bool supported;             /* safe attach allowed */
	const char *why_not;        /* when not supported: the reason, for the log */
};
/* what the family brings up: a PSP (GC 9 APUs on), MES (GC 11 on), and SMU waits through smu_cmn (swsmu: GC 10.3 on
   and Renoir-class GC 9.3; SI/CIK/VI and Raven use the older DPM/powerplay paths, whose waits amdgpu keeps) */
bool nmx_amd_has_psp(const struct nmx_amd_chip *c);
bool nmx_amd_has_mes(const struct nmx_amd_chip *c);
bool nmx_amd_swsmu(const struct nmx_amd_chip *c);

/* NULL when unknown. An exact device+revision row wins, then an exact device, then a range. */
const struct nmx_amd_chip *nmx_amd_chip_lookup(uint16_t device, uint8_t rev);
/* the row for this card, copied, with its own device ID and revision filled in; false when unknown */
bool nmx_amd_chip_for(uint16_t device, uint8_t rev, struct nmx_amd_chip *out);

/* Raven/Picasso whose internal revision (soc15_get_rev_id) is 0x8 or more are Raven2/Dali/Pollock: amdgpu sets
   AMD_APU_IS_RAVEN2 after discovery and loads raven2_* firmware; this moves the chip to GC 9.2.2 / MP 10.0.1 /
   SDMA 4.1.1 before the firmware is chosen */
void nmx_amd_chip_apply_rev(struct nmx_amd_chip *c, uint32_t internal_rev);

/*
 * True for the IDs Apple's own AMD drivers match on macOS 26.7.1 (the IOPCIMatch lists of AMD9500Controller,
 * AMD10000Controller, AMDRadeonX4000/X5000/X6000 and AMDRadeonX6000Framebuffer, read from an installed system).
 * NMXGPU leaves these cards to Apple's driver.
 */
bool nmx_amd_apple_native(uint16_t device);

/*
 * The firmware files amdgpu requests, and fails without, for a chip's IP versions. Names are derived the way
 * amdgpu_ucode_ip_version_decode derives them (legacy codenames for the early RDNA 2 parts, "gc_11_0_0" style
 * otherwise), so the list follows whatever versions the card's discovery table reports. alt[i], when not empty, is
 * a file amdgpu accepts instead of name[i] (GC 11's MES falls back from mes_2 to mes), or several separated by '|'
 * where amdgpu picks the image by revision or by a memory-controller register no ID can predict (SI's si58 MC
 * image, Polaris's _2 CP images and _k/_k2/_sk SMC images, Raven's rlc_am4/kicker_rlc). Returns the count.
 */
int nmx_amd_firmware_for(const struct nmx_amd_chip *chip, bool with_display, struct nmx_fw_list *out);

/* every firmware present, else ENOFW with the first missing name in the recorded line; no register is touched */
enum nmx_safe_res nmx_safe_check_firmware(struct nmx_safe_ctx *c, const struct nmx_amd_chip *chip);

#ifdef __cplusplus
}
#endif
#endif
