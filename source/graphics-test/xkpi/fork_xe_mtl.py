# fork_xe_mtl.py <xe-src>: the edits Meteor Lake, Arrow Lake and Lunar Lake need in Intel's 6.14 xe on macOS. Runs after
# fork_xe.py on the fresh copy all-xe.sh makes. Every anchor is exact with an asserted count; each file is rewritten
# atomically. Nothing here applies to a platform without a GSC (everything older than Meteor Lake, Battlemage, Panther
# Lake) or to an attach that keeps xe's display code on: the GGTT call returns at once unless the kext asked for a
# render-only attach (nmx_xe_bootfb.c), and the GSC line is reached only where a GSC firmware was loaded.
import os, sys
root = sys.argv[1]

def read(name):
    return open(os.path.join(root, name)).read()

def edit(name, pairs):
    p = os.path.join(root, name)
    t = open(p).read()
    for old, new, n in pairs:
        assert t.count(old) == n, (name, old[:70], t.count(old))
        t = t.replace(old, new)
    open(p + ".tmp", "w").write(t)
    os.replace(p + ".tmp", p)

# Prerequisite, not repeated here: the always-awake runtime-PM answers that fork_xe.py applies. Its
# own note: LinuxKPI's pm_runtime_get_if_active/in_use return -EINVAL, and xe's GuC reply worker gave up on that and
# dropped every reply. Meteor and Lunar Lake load GuC, HuC and GSC through those replies, so a tree without it stops.
if "\treturn pm_runtime_get_if_active(xe->drm.dev) > 0;\n" in read("xe_pm.c"):
    sys.exit("fork_xe_mtl.py: xe_pm.c still answers runtime-PM through LinuxKPI; apply fork_xe.py first")
assert "nmx_xe_reserve_boot_scanout" not in read("xe_ggtt.c"), "already applied: run on a fresh copy of the pristine tree"

# Render-only attach: keep the firmware's scanout mapped across the first GGTT clear (override/xe/nmx_xe_bootfb.c).
edit("xe_ggtt.c", [
    ('#include "xe_wopcm.h"\n',
     '#include "xe_wopcm.h"\n\n/* nmx: render-only attach keeps the firmware\'s scanout mapped (override/xe/nmx_xe_bootfb.c) */\n'
     'void nmx_xe_reserve_boot_scanout(struct xe_ggtt *ggtt);\n', 1),
    ("\txe_map_memset(xe, &ggtt->scratch->vmap, 0, 0, ggtt->scratch->size);\n\n\txe_ggtt_initial_clear(ggtt);\n",
     "\txe_map_memset(xe, &ggtt->scratch->vmap, 0, 0, ggtt->scratch->size);\n\n"
     "\tnmx_xe_reserve_boot_scanout(ggtt);\n\txe_ggtt_initial_clear(ggtt);\n", 1),
])

# GSC on macOS: the firmware loads and HuC is authenticated through it (6.14 xe_gsc.c gsc_upload_and_init) before the
# proxy start, which needs Linux's MEI GSC proxy driver. CONFIG_INTEL_MEI_GSC_PROXY is not set in this build, so
# xe_gsc_proxy_init() returned -ENODEV without adding the component, and xe_gsc_proxy_start() returns -ENODEV for the
# same reason; 6.14 then records the GSC as LOAD_FAIL. The state is left exactly as Intel's code sets it. The line says
# which part failed and what it costs (HDCP 2.x and protected content), so a field log does not read as a broken GSC.
edit("xe_gsc.c", [
    ("\t\tret = gsc_upload_and_init(gsc);\n\t\tif (ret && ret != -EEXIST)\n",
     "\t\tret = gsc_upload_and_init(gsc);\n"
     "\t\tif (ret == -ENODEV && !gsc->proxy.component_added && xe_uc_fw_is_loaded(&gsc->fw))\n"
     "\t\t\txe_gt_info(gt, \"nmx: GSC firmware is loaded; its proxy needs Linux's MEI driver, which macOS lacks, \"\n"
     "\t\t\t\t   \"so HDCP 2.x and protected content stay off (HuC authentication does not need it)\\n\");\n"
     "\t\tif (ret && ret != -EEXIST)\n", 1),
])
print("xe Meteor/Arrow/Lunar Lake fork applied")
