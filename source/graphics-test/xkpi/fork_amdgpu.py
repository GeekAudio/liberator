# fork_amdgpu.py <drm-kmod> <override/amd>: the port's forms of four amdgpu sources, made from the pristine tree.
# Each edit is anchored on an exact, unique piece of the original and asserted; everything else stays the driver's.
#   gmc_v12_0.c / gmc_v11_0.c: the pre-OS buffer covers the boot framebuffer the Mac is still drawing into
#                              (nmx_amdgpu_boot_fb.c), and a GART page fault prints the table entry the CPU wrote.
#   amdgpu_psp.c:              the PSP's buffer addresses, each firmware load's source, and the raw response buffer
#                              of the first failed command.
#   amdgpu_ucode.c:            where the firmware buffer is.
#   gmc_v6_0.c ... gmc_v10_0.c: GCN 1-3, the GC 9 APUs and GC 10.3 read the pre-OS buffer's size from the display registers;
#                              when the console the Mac booted with lies in this GPU's aperture the reservation
#                              grows to cover it, and is kept, as on GC 11/12 (nmx_amdgpu_boot_fb.c).
#   amdgpu_device.c / smu_cmn.c and psp_wait_for in amdgpu_psp.c: safe attach (nmx_amdgpu_safe*.c). Every PSP and SMU
#                              mailbox wait is bounded and ends on a dead device or a firmware NAK; RDNA 4 blocks are
#                              brought up as a staged ladder with budgets; a reset on init that would blank the
#                              firmware's screen is refused; the failing step is recorded for NVRAM.
#   gfx_v12_0.c / mes_v12_0.c: with MES owning the KIQ (unified MES, GC 12) the KIQ ring is set up by nobody, so its
#                              ready flag stays clear and its lock is initialised; a failed start otherwise unwound
#                              through that lock and panicked (RX 9060 XT).
import pathlib, sys
src = pathlib.Path(sys.argv[1]) / "drivers/gpu/drm/amd/amdgpu"
dst = pathlib.Path(sys.argv[2])
dst.mkdir(parents=True, exist_ok=True)

def fork(name, edits, base=None):
    s = ((base or src) / name).read_text()
    for old, new in edits:
        assert s.count(old) == 1, (name, old[:70], s.count(old))
        s = s.replace(old, new, 1)
    (dst / name).write_text(s)
    print("forked", name)

GART_ENTRY = '''\t\tdev_err(adev->dev, "  in page starting at address 0x%016llx from client %d\\n",
\t\t\t\taddr, entry->client_id);
\t\t/* macOS port: for a GART address, the table entry as the CPU wrote it (once). Zero or pixel values mean
\t\t   another writer owns that video memory; an intact entry points at the hub's own view of the table. */
\t\tif (entry->vmid == 0 && adev->gart.ptr != NULL && addr >= adev->gmc.gart_start &&
\t\t    addr < adev->gmc.gart_end) {
\t\t\tstatic int shown;

\t\t\tif (!shown) {
\t\t\t\tshown = 1;
\t\t\t\tdev_err(adev->dev, "  GART entry for that page: 0x%016llx (table at 0x%016llx)\\n",
\t\t\t\t\t(unsigned long long)readq((u8 *)adev->gart.ptr +
\t\t\t\t\t\t((addr - adev->gmc.gart_start) >> AMDGPU_GPU_PAGE_SHIFT) * 8),
\t\t\t\t\tamdgpu_bo_gpu_offset(adev->gart.bo));
\t\t\t}
\t\t}
'''
GART_ENTRY_OLD = '''\t\tdev_err(adev->dev, "  in page starting at address 0x%016llx from client %d\\n",
\t\t\t\taddr, entry->client_id);
'''
KEEP = ("\tamdgpu_gmc_get_vbios_allocations(adev);\n",
        "\tamdgpu_gmc_get_vbios_allocations(adev);\n"
        "\t/* macOS port: a reservation made for the boot framebuffer stays for the device's life */\n"
        "\tnmx_amdgpu_boot_fb_keep(adev);\n")

fork("gmc_v12_0.c", [
    ('#include "umc_v8_14.h"\n', '#include "umc_v8_14.h"\n#include "nmx_amdgpu.h"\n'),
    ("static unsigned gmc_v12_0_get_vbios_fb_size(struct amdgpu_device *adev)\n{\n\treturn 0;\n}\n",
     "static unsigned gmc_v12_0_get_vbios_fb_size(struct amdgpu_device *adev)\n{\n"
     "\t/* macOS port: the display registers report no pre-OS buffer here; the boot framebuffer the Mac still draws\n"
     "\t   into is reserved from where the kext found it (nmx_amdgpu_boot_fb.c) */\n"
     "\treturn nmx_amdgpu_boot_fb_size(adev, 0);\n}\n"),
    KEEP,
    (GART_ENTRY_OLD, GART_ENTRY),
    ("\tif ((adev->gfx.kiq[0].ring.sched.ready || adev->mes.ring[0].sched.ready) &&\n",
     "\t/* macOS port: a KIQ ring MES owns was never set up here; do not take its path on that flag alone */\n"
     "\tif (((adev->gfx.kiq[0].ring.sched.ready && !(adev->enable_mes_kiq && adev->enable_uni_mes)) ||\n"
     "\t     adev->mes.ring[0].sched.ready) &&\n"),
])

fork("gfx_v12_0.c", [
    ("\tadev->gfx.kiq[0].ring.sched.ready = enable;\n\n\tudelay(50);\n",
     "\t/* macOS port: with MES owning the KIQ (unified MES) nothing sets that ring up, so it is never ready;\n"
     "\t   a stale flag sent a failed start's unwind through a lock that was never initialised */\n"
     "\tif (!(adev->enable_mes_kiq && adev->enable_uni_mes))\n"
     "\t\tadev->gfx.kiq[0].ring.sched.ready = enable;\n\n\tudelay(50);\n"),
])

fork("mes_v12_0.c", [
    ("\tadev->mes.enable_legacy_queue_map = true;\n",
     "\tadev->mes.enable_legacy_queue_map = true;\n"
     "\t/* macOS port: the KIQ ring's lock is initialised even when MES owns the ring and no ring init runs, so a\n"
     "\t   stray use fails as a ring error instead of a lock taken before its init */\n"
     "\tspin_lock_init(&adev->gfx.kiq[0].ring_lock);\n"),
])

fork("gmc_v11_0.c", [
    ('#include "athub_v3_0.h"\n', '#include "athub_v3_0.h"\n#include "nmx_amdgpu.h"\n'),
    ("\t\t\t\tREG_GET_FIELD(pitch, HUBPREQ0_DCSURF_SURFACE_PITCH, PITCH) *\n\t\t\t\t4);\n\t}\n\n\treturn size;\n}\n",
     "\t\t\t\tREG_GET_FIELD(pitch, HUBPREQ0_DCSURF_SURFACE_PITCH, PITCH) *\n\t\t\t\t4);\n\t}\n\n"
     "\t/* macOS port: at least the boot framebuffer the Mac still draws into (nmx_amdgpu_boot_fb.c) */\n"
     "\treturn nmx_amdgpu_boot_fb_size(adev, size);\n}\n"),
    KEEP,
])

fork("amdgpu_psp.c", [
    ('#include "amdgpu.h"\n', '#include "amdgpu.h"\n#include "nmx_amdgpu_safe_glue.h"\n'),
    ("\tif (psp->adev->no_hw_access)\n\t\treturn 0;\n\n\tfor (i = 0; i < adev->usec_timeout; i++) {\n"
     "\t\tval = RREG32(reg_index);\n\t\tif (check_changed) {\n",
     "\tif (psp->adev->no_hw_access)\n\t\treturn 0;\n\n"
     "\t/* macOS port: the same wait, bounded in wall time and iterations, ended at once by a device that reads\n"
     "\t   all ones or a response flag with an error status, and by the stage budget (nmx_amdgpu_safe.c) */\n"
     "\treturn nmx_amdgpu_safe_psp_wait(adev, reg_index, reg_val, mask, check_changed);\n\n"
     "\tfor (i = 0; i < adev->usec_timeout; i++) {\n"
     "\t\tval = RREG32(reg_index);\n\t\tif (check_changed) {\n"),
    ("\t\t\t\t      (void **)&psp->cmd_buf_mem);\n\tif (ret)\n\t\tgoto failed2;\n\n\treturn 0;\n",
     "\t\t\t\t      (void **)&psp->cmd_buf_mem);\n\tif (ret)\n\t\tgoto failed2;\n\n"
     "\t/* macOS port: where the PSP's buffers are, so a fault address in a log can be placed */\n"
     "\tdev_info(adev->dev, \"psp buffers: private 0x%llx (%s), fence 0x%llx, cmd 0x%llx\\n\",\n"
     "\t\t psp->fw_pri_mc_addr,\n"
     "\t\t (amdgpu_sriov_vf(adev) || adev->debug_use_vram_fw_buf) ? \"VRAM\" : \"GTT\",\n"
     "\t\t psp->fence_buf_mc_addr, psp->cmd_buf_mc_addr);\n\n\treturn 0;\n"),
    ("\t\t\t\tpsp->cmd_buf_mem->cmd_id,\n\t\t\t\tpsp->cmd_buf_mem->resp.status);\n",
     "\t\t\t\tpsp->cmd_buf_mem->cmd_id,\n\t\t\t\tpsp->cmd_buf_mem->resp.status);\n"
     "\t\t/* macOS port: once, the response buffer as the CPU reads it, so a buffer another writer has overwritten\n"
     "\t\t   (the boot framebuffer's pixels, for one) can be told from a PSP answer */\n"
     "\t\t{\n"
     "\t\t\tstatic int dumped;\n"
     "\t\t\tconst u32 *w = (const u32 *)psp->cmd_buf_mem;\n\n"
     "\t\t\tif (!dumped) {\n"
     "\t\t\t\tdumped = 1;\n"
     "\t\t\t\tdev_warn(psp->adev->dev,\n"
     "\t\t\t\t\t \"psp response buffer: %08x %08x %08x %08x %08x %08x %08x %08x, fence %u wanted %d, %s\\n\",\n"
     "\t\t\t\t\t w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7],\n"
     "\t\t\t\t\t *((unsigned int *)psp->fence_buf), index, timeout ? \"answered\" : \"timed out\");\n"
     "\t\t\t}\n"
     "\t\t}\n"),
    ("\tret = psp_prep_load_ip_fw_cmd_buf(psp, ucode, cmd);\n\tif (!ret) {\n",
     "\t/* macOS port: each firmware the PSP is asked to load, with its source (one line per firmware) */\n"
     "\tdev_info(psp->adev->dev, \"psp loading %s: 0x%x bytes at 0x%llx\\n\",\n"
     "\t\t amdgpu_ucode_name(ucode->ucode_id), ucode->ucode_size, ucode->mc_addr);\n"
     "\tret = psp_prep_load_ip_fw_cmd_buf(psp, ucode, cmd);\n\tif (!ret) {\n"),
])

fork("amdgpu_ucode.c", [
    ("\t\t} else if (amdgpu_sriov_vf(adev)) {\n\t\t\tmemset(adev->firmware.fw_buf_ptr, 0, adev->firmware.fw_size);\n\t\t}\n",
     "\t\t} else if (amdgpu_sriov_vf(adev)) {\n\t\t\tmemset(adev->firmware.fw_buf_ptr, 0, adev->firmware.fw_size);\n\t\t}\n"
     "\t\t/* macOS port: where the firmware buffer is, so a fault address in a log can be placed */\n"
     "\t\tdev_info(adev->dev, \"firmware buffer: 0x%x bytes at 0x%llx (%s)\\n\", adev->firmware.fw_size,\n"
     "\t\t\t adev->firmware.fw_buf_mc,\n"
     "\t\t\t (amdgpu_sriov_vf(adev) || adev->debug_use_vram_fw_buf) ? \"VRAM\" : \"GTT\");\n"),
])

fork("amdgpu_device.c", [
    ('#include "amdgpu.h"\n', '#include "amdgpu.h"\n#include "nmx_amdgpu_safe_glue.h"\n'),
    ("\tadev->pm.pp_feature = amdgpu_pp_feature_mask;\n",
     "\t/* macOS port: safe attach. Reads the card's state before any write, checks every firmware file, wraps each\n"
     "\t   IP block so RDNA 4 comes up as a staged ladder with time budgets, and leaves the media blocks off */\n"
     "\tr = nmx_amdgpu_safe_early(adev);\n"
     "\tif (r)\n"
     "\t\treturn r;\n\n"
     "\tadev->pm.pp_feature = amdgpu_pp_feature_mask;\n"),
    ("\tif (!amdgpu_sriov_vf(adev) && amdgpu_asic_need_reset_on_init(adev)) {\n"
     "\t\tif (adev->gmc.xgmi.num_physical_nodes) {\n",
     "\tif (!amdgpu_sriov_vf(adev) && amdgpu_asic_need_reset_on_init(adev)) {\n"
     "\t\t/* macOS port: this reset is a mode 1 reset and resets the display engine too; with the Mac's\n"
     "\t\t   console on this GPU it is refused and the attach stops, so the screen stays as the firmware left it */\n"
     "\t\tr = nmx_amdgpu_safe_reset_gate(adev);\n"
     "\t\tif (r) {\n"
     "\t\t\tdev_err(adev->dev, \"reset on init refused: the console is on this GPU or could not be located\\n\");\n"
     "\t\t\tgoto failed;\n"
     "\t\t}\n"
     "\t\tif (adev->gmc.xgmi.num_physical_nodes) {\n"),
    ("\t\t\t\tamdgpu_reset_method = tmp;\n\t\t}\n\n\t\tif (r) {\n"
     "\t\t  dev_err(adev->dev, \"asic reset on init failed\\n\");\n",
     "\t\t\t\tamdgpu_reset_method = tmp;\n\t\t}\n\n"
     "\t\tnmx_amdgpu_safe_reset_done(adev, r);\n"
     "\t\tif (r) {\n"
     "\t\t  dev_err(adev->dev, \"asic reset on init failed\\n\");\n"),
])

fork("smu_cmn.c", [
    ('#include "smu_cmn.h"\n', '#include "smu_cmn.h"\n#include "nmx_amdgpu_safe_glue.h"\n'),
    ("\tfor ( ; timeout > 0; timeout--) {\n\t\treg = RREG32(smu->resp_reg);\n"
     "\t\tif ((reg & MP1_C2PMSG_90__CONTENT_MASK) != 0)\n\t\t\tbreak;\n\n\t\tudelay(1);\n\t}\n",
     "\t/* macOS port: the same wait (usec_timeout x 20), bounded in wall time too and ended by the stage budget;\n"
     "\t   all ones is a device that is gone, not a response (nmx_amdgpu_safe.c) */\n"
     "\t(void)timeout;\n"
     "\treg = nmx_amdgpu_safe_smu_poll(adev, smu->resp_reg);\n"),
], base=src.parent / "pm/swsmu")

OLD_FB_NOTE = ("\t/* macOS port: the reservation covers the boot framebuffer the Mac still draws into, when it is in this\n"
               "\t   GPU's aperture (nmx_amdgpu_boot_fb.c); otherwise the size the display registers report */\n")
for name, inc, tail in (
        ("gmc_v6_0.c", '#include "gmc_v6_0.h"\n', "\t\t\t4);\n\t}\n\treturn size;\n}\n"),
        ("gmc_v7_0.c", '#include "gmc_v7_0.h"\n', "\t\t\t4);\n\t}\n\n\treturn size;\n}\n"),
        ("gmc_v8_0.c", '#include "gmc_v8_0.h"\n', "\t\t\t4);\n\t}\n\n\treturn size;\n}\n"),
        ("gmc_v9_0.c", '#include "gmc_v9_0.h"\n', "\t\t\tbreak;\n\t\t}\n\t}\n\n\treturn size;\n}\n"),
        # GC 10.3 (Navi 2x, Rembrandt, Raphael, Mendocino): upstream reserves only HUBP0's viewport at offset 0 and
        # frees it after init (keep_stolen_vga_memory is false for Navi 2x); the console must stay covered
        ("gmc_v10_0.c", '#include "gmc_v10_0.h"\n', "\t\t\t\t4);\n\t}\n\n\treturn size;\n}\n")):
    fork(name, [
        (inc, inc + '#include "nmx_amdgpu.h"\n'),
        (tail, tail.replace("\treturn size;\n}\n", OLD_FB_NOTE + "\treturn nmx_amdgpu_boot_fb_size(adev, size);\n}\n")),
        KEEP,
    ])
