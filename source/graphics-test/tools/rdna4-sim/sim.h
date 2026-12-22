/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * A simulated AMD GPU (RDNA 2, 3, 3.5 and 4; discrete and APU) for testing safe attach without a card.
 *
 * It models what the safe-attach guards look at, nothing more: the PSP bootloader mailbox (C2PMSG_35/36), the sOS
 * sign of life (C2PMSG_81), the PSP ring-create mailbox (C2PMSG_64/69-71), the SMU message mailbox (MP1
 * C2PMSG_66/82/90), the memory controller's frame buffer window (MMHUB FB_LOCATION_BASE/TOP), ring fences, a mode 1
 * reset, and a display-engine register range whose writes are counted. Time is virtual: every register read costs
 * 1 us and every delay advances the clock, so a 100 ms timeout runs in microseconds of real time.
 *
 * The mailbox protocol is psp_v14_0.c's and smu_cmn.c's (Linux amdgpu, MIT). Register offsets inside each IP are
 * the mp_14_0_2 / mmhub_4_1_0 headers'; the IP base addresses are model values (a real card reports its own through
 * IP discovery, and the kext reads them from there).
 *
 * Faults are injected one at a time; a run that never ends is detected (virtual time or read count past a limit)
 * and reported as a hang instead of hanging the test.
 */
#ifndef RDNA4_SIM_H
#define RDNA4_SIM_H

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include "nmx_amdgpu_safe.h"

/* model IP bases (dwords) and the registers inside them */
#define SIM_MP0              0x16000u
#define SIM_C2P(n)           (SIM_MP0 + 0x40u + (n))     /* regMPASP_SMN_C2PMSG_n: 35 -> 0x63, 81 -> 0x91 */
#define SIM_MP1              0x16200u
#define SIM_SMU_MSG          (SIM_MP1 + 0x82u)           /* regMP1_SMN_C2PMSG_66 */
#define SIM_SMU_ARG          (SIM_MP1 + 0x92u)           /* regMP1_SMN_C2PMSG_82 */
#define SIM_SMU_RESP         (SIM_MP1 + 0x9Au)           /* regMP1_SMN_C2PMSG_90 */
#define SIM_MMHUB            0x1A000u
#define SIM_FB_BASE          (SIM_MMHUB + 0x554u)        /* regMMMC_VM_FB_LOCATION_BASE */
#define SIM_FB_TOP           (SIM_MMHUB + 0x555u)        /* regMMMC_VM_FB_LOCATION_TOP */
#define SIM_FENCE_PSP        0x7F000u                    /* model: the PSP fence buffer, read as a register */
#define SIM_FENCE_GFX        0x7F010u
#define SIM_FENCE_SDMA       0x7F020u
#define SIM_FENCE_MES        0x7F030u
#define SIM_DCN_LO           0x12000u                    /* model: the display engine's registers */
#define SIM_DCN_HI           0x13FFFu
#define SIM_HDP              0x0F00u                     /* model: a register the common block writes */
#define SIM_MEMSIZE          0x150Au                     /* mmCONFIG_MEMSIZE (bif_3_0/4_1/5_0): SI/CIK/VI post check */

/* psp_v14_0.c PSP_BL__* bootloader commands */
#define BL_LOAD_KDB          0x00080000u
#define BL_LOAD_SPL          0x10000000u
#define BL_LOAD_SYSDRV       0x00010000u
#define BL_LOAD_SOCDRV       0x000B0000u
#define BL_LOAD_INTFDRV      0x000D0000u
#define BL_LOAD_HADDRV       0x000C0000u
#define BL_LOAD_RASDRV       0x000E0000u
#define BL_LOAD_IPKEYMGRDRV  0x000F0000u
#define BL_LOAD_SOSDRV       0x00020000u
#define BL_LOAD_DBGDRV       0x000C0000u     /* psp_v13_0: the same command psp_v14_0 calls HAD */
#define GFX_CTRL_CMD_ID_INIT_GPCOM_RING 0x00020000u      /* psp_gfx_if.h */

enum sim_fault {
	F_NONE = 0,
	F_DEAD_AT_START,        /* every read is all ones from power on */
	F_DEAD_IN_PSP,          /* the card falls off the bus at its first PSP command (bootloader, or ring create on an APU) */
	F_BL_NEVER_READY,       /* the PSP bootloader never sets C2PMSG_35 bit 31 */
	F_SOS_NEVER_ALIVE,      /* the sOS load is accepted and never signs life */
	F_RING_NAK,             /* ring create answers flag + status 0x0004 */
	F_SMU_SILENT,           /* the SMU never answers */
	F_SMU_FAIL,             /* the SMU answers 0xFF (SMU_RESP_CMD_FAIL) */
	F_SMU_ALL_ONES,         /* the SMU response register reads all ones */
	F_GFX_FENCE_STUCK,      /* the GFX ring test's fence never signals (an unbounded fence wait) */
	F_CLOCK_STUCK,          /* the monotonic clock never advances */
	F_PROVISIONED,          /* a driver already ran this boot: sOS sign of life set (SI/CIK/VI: the SMC is running) */
	F_UNPOSTED,             /* no VBIOS/GOP post: FB_LOCATION never set */
	F_MISSING_FW,           /* one firmware file is not installed (sim.missing_fw) */
};

struct sim {
	enum sim_fault fault;
	const char *missing_fw;
	bool dead;

	/* virtual time and the hang detector */
	uint64_t t_us, t_frozen;
	uint64_t reads, read_limit, time_limit_us;
	jmp_buf hang;
	bool hung;

	/* the kext watchdog, emulated: called each time virtual time crosses a 500 ms boundary */
	struct nmx_safe_ctx *watch_ctx;
	uint64_t next_watch_us;

	/* mailboxes */
	uint32_t c2p35, c2p36, c2p64, c2p69, c2p70, c2p71, c2p81;
	uint64_t bl_ready_at, sos_at, ring_at;
	uint32_t smu_msg, smu_arg, smu_resp;
	uint64_t smu_at;
	uint32_t fb_base, fb_top;
	uint32_t memsize;           /* CONFIG_MEMSIZE in MiB, 0 when the VBIOS never posted */
	bool smc_running;           /* cik/vi_need_reset_on_init's test: the SMC clock is not disabled */
	uint32_t fence[4];          /* psp, gfx, sdma, mes: last signalled value */
	uint32_t fence_pending[4];
	uint64_t fence_at[4];
	bool fence_released;        /* force completion from the abort */

	/* what the driver did */
	unsigned writes, display_writes, mode1_resets, mode2_resets, bl_cmds, sos_loads, smu_msgs, optional_runs;
	bool bus_master;            /* the GPU can DMA to host memory (cleared by the abort's halt) */
	bool released_while_dma;    /* fences were released while bus mastering was still on */
	uint32_t sched_reg, sched_val;      /* one register write the test schedules (a status that settles) */
	uint64_t sched_at;
	unsigned stages_started[NMX_ST_COUNT];
	bool screen_blanked;
	char line[NMX_SAFE_LINE];
	unsigned lines;
};

void sim_init(struct sim *s, enum sim_fault f);
/* an APU: the platform firmware has started the PSP (sOS signs life) before any driver runs */
void sim_set_apu(struct sim *s);
/* the register (C2PMSG_35 only) takes val after us of virtual time */
void sim_schedule_write(struct sim *s, uint32_t reg, uint32_t val, uint64_t us);
/* the hooks the safe core uses */
struct nmx_safe_hal sim_hal(struct sim *s);
/* driver writes go here (the core itself only reads) */
void sim_wreg(struct sim *s, uint32_t reg, uint32_t val);
uint32_t sim_rreg(struct sim *s, uint32_t reg);
void sim_delay(struct sim *s, uint32_t us);
/* the reset amdgpu issues on init when the sOS is alive: resets the display engine with the rest of the chip */
void sim_mode1_reset(struct sim *s);
/* the preflight's registers for this model */
struct nmx_safe_regs sim_regs(void);

/*
 * The attach as amdgpu performs it, replayed against the simulator: early init (preflight, firmware check, each
 * block's firmware request), the reset on init, then hw_init of common, GMC, IH, PSP (psp_v14_0's bootloader chain,
 * sOS load, ring create, a firmware load per image), SMU (TestMessage), GFX, SDMA (ring tests), the optional
 * blocks, MES and late init, stopping at the first error as amdgpu_device_ip_init does. The waits go through the
 * core exactly as the forked psp_wait_for and __smu_cmn_poll_stat call it. Returns 0 or a negative errno.
 */
int sim_attach(struct sim *s, struct nmx_safe_ctx *c, const struct nmx_amd_chip *chip, int usec_timeout);
/* the bootloader components the model loads before the sOS for this chip's PSP generation */
unsigned sim_chain_len(const struct nmx_amd_chip *chip);

#endif
