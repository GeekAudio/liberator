# fork_xe.py <xe-src>: the few places where Intel's 6.14 xe needs a macOS form. Everything else is Intel's file
# unchanged. Every anchor is exact with an asserted count, each file is rewritten atomically, and the script runs
# on a fresh copy of the pristine tree each build (all-xe.sh rsyncs xe-src first).
import os, sys
root = sys.argv[1]

def edit(name, pairs):
    p = os.path.join(root, name)
    t = open(p).read()
    for old, new, n in pairs:
        assert t.count(old) == n, (name, old[:70], t.count(old))
        t = t.replace(old, new)
    open(p + ".tmp", "w").write(t)
    os.replace(p + ".tmp", p)

def cut(name, start, end, replacement=""):
    p = os.path.join(root, name)
    t = open(p).read()
    assert t.count(start) == 1 and t.count(end) == 1, (name, start[:50])
    i, j = t.index(start), t.index(end)
    assert i < j
    t = t[:i] + replacement + t[j:]
    open(p + ".tmp", "w").write(t)
    os.replace(p + ".tmp", p)

# Resizable BAR: under macOS the PCI windows belong to IOPCIFamily and are fixed by the firmware/boot loader
# (OpenCore's ResizeAppleGpuBars) before the kernel starts, so the port uses the BAR as it finds it.
cut("xe_vram.c", "static void\n_resize_bar(struct xe_device *xe, int resno, resource_size_t size)\n",
    "static bool resource_is_valid(struct pci_dev *pdev, int bar)\n")
edit("xe_vram.c", [("\tresize_vram_bar(xe);\n", "\t/* the BAR stays the size the firmware gave it (see fork_xe.py) */\n", 1)])

# drm-kmod's drm_file keeps the opener's pid as a pid_t (no struct pid), and its TTM takes no address_space
# (amdgpu passes NULL on FreeBSD for the same reason).
edit("xe_device.c", [
    ("get_pid_task(rcu_access_pointer(file->pid), PIDTYPE_PID)", "get_pid_task(file->pid, PIDTYPE_PID)", 1),
    ("\t\t\t      xe->drm.anon_inode->i_mapping,\n", "\t\t\t      NULL,\n", 1),
])

# user fences and VM snapshots written/read by a worker thread in the owning process's memory: the port's form of
# kthread_use_mm + copy_*_user (nmx_mm_copy.c)
edit("xe_sync.c", [
    ("\t\tkthread_use_mm(ufence->mm);\n\t\tif (copy_to_user(ufence->addr, &ufence->value, sizeof(ufence->value)))\n",
     "\t\tif (nmx_mm_copy_to_user(ufence->mm, ufence->addr, &ufence->value, sizeof(ufence->value)))\n", 1),
    ("\t\tkthread_unuse_mm(ufence->mm);\n", "", 1),
])
edit("xe_vm.c", [
    ("\t\t\tkthread_use_mm(snap->snap[i].mm);\n\t\t\tif (!copy_from_user(snap->snap[i].data, userptr, snap->snap[i].len))\n",
     "\t\t\tif (!nmx_mm_copy_from_user(snap->snap[i].mm, snap->snap[i].data, userptr, snap->snap[i].len))\n", 1),
    ("\t\t\tkthread_unuse_mm(snap->snap[i].mm);\n", "", 1),
])

# LinuxKPI's ktime_get_*_ns return s64; xe's clock table holds u64 (*)(void). Same values, matching types.
edit("xe_query.c", [("\t\treturn &ktime_get_", "\t\treturn &nmx_ktime_get_", 5)])

# runtime-PM state is not tracked per device on macOS; this helper only silences a debug warning on Linux
edit("xe_pm.c", [
    ("\treturn dev->power.runtime_status == RPM_SUSPENDING ||\n\t\tdev->power.runtime_status == RPM_RESUMING ||\n"
     "\t\tpm_suspend_target_state != PM_SUSPEND_ON;\n",
     "\t(void)dev;\n\treturn false;\n", 1),
])

# no SR-IOV under macOS (pci_driver has no sriov_configure in LinuxKPI); the PF path is never entered
edit("xe_pci.c", [("\t.sriov_configure = xe_pci_sriov_configure,\n", "", 1)])
# every PCI bridge under macOS is driven by IOPCIFamily, so the "unbound bridge" case cannot arise
edit("xe_pm.c", [("\tif (!bridge->driver) {\n\t\tdrm_warn(&xe->drm, \"unbounded parent pci bridge, device won't support any PM support.\\n\");\n"
                  "\t\tdevice_set_pm_not_required(&pdev->dev);\n\t}\n",
                  "\t/* the bridge is IOPCIFamily's: always bound */\n", 1)])
# Panther Lake firmware: 6.14 xe probes PTL (when forced) but names no GuC/HuC blob for it; later Intel trees add
# xe/ptl_guc_70.bin and xe/ptl_huc.bin, which linux-firmware ships. The same minimum GuC version as LNL/BMG is used.
# PTL's GSC (release 105) is not added: 6.14's GSC code knows release 102/104 only, so HuC stays unauthenticated there.
edit("xe_uc_fw.c", [
    ("\tfw_def(BATTLEMAGE,\tmajor_ver(xe,\tguc,\tbmg,\t70, 29, 2))\t\\\n",
     "\tfw_def(PANTHERLAKE,\tmajor_ver(xe,\tguc,\tptl,\t70, 29, 2))\t\\\n\tfw_def(BATTLEMAGE,\tmajor_ver(xe,\tguc,\tbmg,\t70, 29, 2))\t\\\n", 1),
    ("\tfw_def(BATTLEMAGE,\tno_ver(xe,\thuc,\t\tbmg))\t\t\\\n",
     "\tfw_def(PANTHERLAKE,\tno_ver(xe,\thuc,\t\tptl))\t\t\\\n\tfw_def(BATTLEMAGE,\tno_ver(xe,\thuc,\t\tbmg))\t\t\\\n", 1),
])
# acpi_target_system_state() is declared by Linux's linux/acpi.h, which xe_display.c gets indirectly on Linux only
edit("display/xe_display.c", [('#include "intel_acpi.h"\n', '#include "intel_acpi.h"\n#include <linux/acpi.h>\n', 1)])

# ---- Panther Lake as an SR-IOV virtual function, and the port bugs that stopped xe on it -----------------------------
# Idea and findings: the Panther Lake VF bring-up documented by the community (see docs/COMMUNITY-DRIVERS.md). Each edit
# below is written against Intel's 6.14 source and carries its own reason.

# 6.14 contains the VF driver but enables it on no platform, so a PTL virtual function was driven as a whole GPU
# (firmware load, PF-only registers). With the flag set, xe_sriov_probe_early() reads the capability register and
# switches to VF mode on a VF; on the physical function nothing changes (sriov_configure is removed above).
edit("xe_pci.c", [("\tPLATFORM(PANTHERLAKE),\n\t.has_display = true,\n\t.require_force_probe = true,\n",
                   "\tPLATFORM(PANTHERLAKE),\n\t.has_display = true,\n\t.has_sriov = true,\n\t.require_force_probe = true,\n", 1)])

# LinuxKPI offers a PCI device to a driver on the vgapci class only when the driver is named "drmn" (drm-kmod renames
# i915 and amdgpu the same way). xe kept its Linux name, registered on plain pci and was never offered the GPU.
edit("xe_pci.c", [("static struct pci_driver xe_pci_driver = {\n\t.name = DRIVER_NAME,\n",
                   "static struct pci_driver xe_pci_driver = {\n\t.name = \"drmn\",\t/* the name LinuxKPI needs to offer a display device */\n", 1)])

# The VF reads GMD_ID through the GuC before the root GT has an MMIO base (upstream later gave read_gmdid() a throwaway
# GT for this); the first register write went through a NULL base. Map the root GT first, and clear the media offset
# the media read leaves on that same GT.
edit("xe_pci.c", [
    ("\t\txe_guc_comm_init_early(&gt->uc.guc);\n\n\t\t/* Don't bother with GMDID if failed to negotiate the GuC ABI */\n",
     "\t\txe_gt_mmio_init(gt);\n\t\txe_guc_comm_init_early(&gt->uc.guc);\n\n\t\t/* Don't bother with GMDID if failed to negotiate the GuC ABI */\n", 1),
    ("\t\tgt->info.id = 0;\n\t\tgt->info.type = XE_GT_TYPE_UNINITIALIZED;\n",
     "\t\tgt->info.id = 0;\n\t\tgt->info.type = XE_GT_TYPE_UNINITIALIZED;\n\t\tgt->mmio.adj_offset = 0;\n\t\tgt->mmio.adj_limit = 0;\n", 1),
])

# Guest-to-GuC calls on a VF happen before xe installs its interrupt handler in 6.14 (upstream moved the handshake
# later). The GuC answers, but nothing reads the reply, so the wait expired. While interrupts are off, drive the reply
# handler by hand every 2 ms inside the same one-second budget. The completion flag is read and written with
# READ_ONCE / WRITE_ONCE (as in newer xe) so the polling loop sees the store.
edit("xe_guc_ct.c", [
    ("\tret = wait_event_timeout(ct->g2h_fence_wq, g2h_fence.done, HZ);\n",
     "\tif (!atomic_read(&ct_to_xe(ct)->irq.enabled)) {\n"
     "\t\tunsigned long nmx_deadline = jiffies + HZ;\n\n"
     "\t\tdo {\n"
     "\t\t\txe_guc_ct_irq_handler(ct);\n"
     "\t\t\tret = wait_event_timeout(ct->g2h_fence_wq, READ_ONCE(g2h_fence.done), msecs_to_jiffies(2));\n"
     "\t\t} while (!ret && time_before(jiffies, nmx_deadline));\n"
     "\t} else {\n"
     "\t\tret = wait_event_timeout(ct->g2h_fence_wq, READ_ONCE(g2h_fence.done), HZ);\n"
     "\t}\n", 1),
    ("\t\tif (g2h_fence.done) {\n", "\t\tif (READ_ONCE(g2h_fence.done)) {\n", 1),
    ("\tg2h_fence->done = true;\n\tsmp_mb();\n", "\tWRITE_ONCE(g2h_fence->done, true);\n\tsmp_mb();\n", 1),
])

# macOS never runtime-suspends the GPU under the driver, but LinuxKPI's pm_runtime_get_if_active/in_use return -EINVAL.
# xe's GuC reply worker and CT fast path give up on that, which dropped every reply. The device is always awake here.
edit("xe_pm.c", [
    ("\treturn pm_runtime_get_if_active(xe->drm.dev) > 0;\n",
     "\t/* always awake on macOS; LinuxKPI's helper is an error stub */\n\tpm_runtime_get_noresume(xe->drm.dev);\n\treturn true;\n", 1),
    ("\treturn pm_runtime_get_if_in_use(xe->drm.dev) > 0;\n",
     "\t/* always awake on macOS (see xe_pm_runtime_get_if_active) */\n\tpm_runtime_get_noresume(xe->drm.dev);\n\treturn true;\n", 1),
    # only a D3cold-capable part makes a resume from memory reclaim unsafe; the SR-IOV exclusion made every buffer move
    # that touches system CCS pages (most user buffers on an Xe3 iGPU) take the no-resume path and warn
    ("\treturn !xe->d3cold.capable && !xe->info.has_sriov;\n", "\treturn !xe->d3cold.capable;\n", 1),
])

# Shutdown of a VF. The driver FLR and the full-GT reset are physical-function registers; a VF reads the FLR-protect
# register as "allowed", wrote the PF-only register, and waited out a 3 s completion on every restart. A VF quiesces
# and asks the GuC to reset its own state instead (as newer xe does).
edit("xe_device.c", [("static bool xe_driver_flr_disabled(struct xe_device *xe)\n{\n"
                      "\treturn xe_mmio_read32(xe_root_tile_mmio(xe), GU_CNTL_PROTECTED) & DRIVERINT_FLR_DIS;\n}\n",
                      "static bool xe_driver_flr_disabled(struct xe_device *xe)\n{\n"
                      "\t/* a VF has no driver FLR: the physical function resets the function */\n"
                      "\tif (IS_SRIOV_VF(xe))\n\t\treturn true;\n\n"
                      "\treturn xe_mmio_read32(xe_root_tile_mmio(xe), GU_CNTL_PROTECTED) & DRIVERINT_FLR_DIS;\n}\n", 1)])
edit("xe_gt_sriov_vf.c", [("\terr = guc_action_vf_reset(guc);\n\tif (unlikely(err))\n"
                           "\t\txe_gt_sriov_err(gt, \"Failed to reset GuC state (%pe)\\n\", ERR_PTR(err));\n\treturn err;\n}\n",
                           "\terr = guc_action_vf_reset(guc);\n\tif (unlikely(err))\n"
                           "\t\txe_gt_sriov_err(gt, \"Failed to reset GuC state (%pe)\\n\", ERR_PTR(err));\n\treturn err;\n}\n\n"
                           "/* the reset a VF is allowed: ask the GuC to drop this function's state */\n"
                           "int xe_gt_sriov_vf_reset(struct xe_gt *gt)\n{\n"
                           "\tif (!xe_device_uc_enabled(gt_to_xe(gt)))\n\t\treturn -ENODEV;\n\n"
                           "\treturn vf_reset_guc_state(gt);\n}\n", 1)])
edit("xe_gt_sriov_vf.h", [("int xe_gt_sriov_vf_bootstrap(struct xe_gt *gt);\n",
                           "int xe_gt_sriov_vf_bootstrap(struct xe_gt *gt);\nint xe_gt_sriov_vf_reset(struct xe_gt *gt);\n", 1)])
edit("xe_gt.c", [("#include \"xe_sriov.h\"\n", "#include \"xe_sriov.h\"\n#include \"xe_gt_sriov_vf.h\"\n", 1),
                 ("static int do_gt_reset(struct xe_gt *gt)\n{\n\tint err;\n\n",
                  "static int do_gt_reset(struct xe_gt *gt)\n{\n\tint err;\n\n"
                  "\tif (IS_SRIOV_VF(gt_to_xe(gt)))\n\t\treturn xe_gt_sriov_vf_reset(gt);\n\n", 1)])

# Memory-based interrupts: Intel's programming note says to treat an engine's user interrupt and the GuC-to-host
# interrupt as always pending when the vector page reports a source. 6.14 acted only when the status byte was also
# set, so a source byte that arrived first lost a fence signal or a GuC reply. Both handlers are idempotent; the
# byte is still consumed.
edit("xe_memirq.c", [
    ("\tif (memirq_received(memirq, status, ilog2(GT_RENDER_USER_INTERRUPT), hwe->name))\n"
     "\t\txe_hw_engine_handle_irq(hwe, GT_RENDER_USER_INTERRUPT);\n",
     "\t/* always assumed set, per the programming note */\n"
     "\tmemirq_received(memirq, status, ilog2(GT_RENDER_USER_INTERRUPT), hwe->name);\n"
     "\txe_hw_engine_handle_irq(hwe, GT_RENDER_USER_INTERRUPT);\n", 1),
    ("\tif (memirq_received(memirq, status, ilog2(GUC_INTR_GUC2HOST), name))\n"
     "\t\txe_guc_irq_handler(guc, GUC_INTR_GUC2HOST);\n",
     "\t/* always assumed set, per the programming note */\n"
     "\tmemirq_received(memirq, status, ilog2(GUC_INTR_GUC2HOST), name);\n"
     "\txe_guc_irq_handler(guc, GUC_INTR_GUC2HOST);\n", 1),
])

# Xe3 render context workarounds that 6.14 lacks (they are part of the context image, so a VF applies them itself):
# 14026781792 (tessellation patch control), 22021007897 (push-constant SBE fix, Xe3 LPG A-steps) and 14024681466
# (fast-clear valign fix).
edit("regs/xe_gt_regs.h", [
    ("#define   DIS_MESH_AUTOSTRIP\t\t\tREG_BIT(15)\n",
     "#define   DIS_MESH_AUTOSTRIP\t\t\tREG_BIT(15)\n#define   DIS_TE_PATCH_CTRL\t\t\tREG_BIT(4)\n", 1),
    ("#define COMMON_SLICE_CHICKEN4\t\t\tXE_REG(0x7300, XE_REG_OPTION_MASKED)\n",
     "#define COMMON_SLICE_CHICKEN4\t\t\tXE_REG(0x7300, XE_REG_OPTION_MASKED)\n"
     "#define XEHP_COMMON_SLICE_CHICKEN4\t\tXE_REG_MCR(0x7300, XE_REG_OPTION_MASKED)\n"
     "#define   SBE_PUSH_CONSTANT_BEHIND_FIX_ENABLE\tREG_BIT(12)\n", 1),
    ("#define   MSC_MSAA_REODER_BUF_BYPASS_DISABLE\tREG_BIT(14)\n",
     "#define   MSC_MSAA_REODER_BUF_BYPASS_DISABLE\tREG_BIT(14)\n#define   FAST_CLEAR_VALIGN_FIX\t\t\tREG_BIT(13)\n", 1),
])
edit("xe_wa.c", [("\t/* Xe3_LPG */\n\t{ XE_RTP_NAME(\"14021490052\"),",
    "\t/* Xe3_LPG */\n"
    "\t{ XE_RTP_NAME(\"14026781792\"),\n"
    "\t  XE_RTP_RULES(GRAPHICS_VERSION_RANGE(3000, 3510), ENGINE_CLASS(RENDER)),\n"
    "\t  XE_RTP_ACTIONS(SET(FF_MODE, DIS_TE_PATCH_CTRL))\n\t},\n"
    "\t{ XE_RTP_NAME(\"22021007897\"),\n"
    "\t  XE_RTP_RULES(GRAPHICS_VERSION_RANGE(3000, 3005), ENGINE_CLASS(RENDER)),\n"
    "\t  XE_RTP_ACTIONS(SET(XEHP_COMMON_SLICE_CHICKEN4, SBE_PUSH_CONSTANT_BEHIND_FIX_ENABLE))\n\t},\n"
    "\t{ XE_RTP_NAME(\"14024681466\"),\n"
    "\t  XE_RTP_RULES(GRAPHICS_VERSION_RANGE(3000, 3005), ENGINE_CLASS(RENDER)),\n"
    "\t  XE_RTP_ACTIONS(SET(XEHP_SLICE_COMMON_ECO_CHICKEN1, FAST_CLEAR_VALIGN_FIX))\n\t},\n"
    "\t{ XE_RTP_NAME(\"14021490052\"),", 1)])
print("xe fork applied")
