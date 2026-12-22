#!/bin/bash
# SOF host driver compile census against the FreeBSD-on-xnu layer (bsdcompat + FreeBSD LinuxKPI), the layer NMXAudio's neighbours
# (the GPU kexts) already use. Question it answers: how much of Linux sound/soc/sof compiles on LinuxKPI as it stands, and what is the
# exact surface the missing "ASoC-lite" (sound/soc.h, pcm, control, IPC and topology glue) has to supply? Syntax-only; nothing is
# linked; only the scratch dir is written; the xkpi tree, the FreeBSD tree and the Linux tree are only read. Same method as n0-census.sh:
# every missing header gets an empty stub, failing files are recompiled until no new missing header shows up (10 rounds), then a
# full error pass with every stub in place.
#
# usage (from <scratch>/b8-sof):
#   sof-census.sh <xkpi dir> <freebsd-src dir (has sys/compat/linuxkpi)> <linux tree> [group...]
# groups (default: core intel amd xtensa):  core = sound/soc/sof/*.c   intel = sound/soc/sof/intel/*.c   amd = sound/soc/sof/amd/*.c   xtensa = sound/soc/sof/xtensa/*.c
#                                 ipc4 = sound/soc/sof/ipc4*.c is already part of core
# <xkpi dir> must hold cc.sh or bsdcompat/ccsrc.sh (the compile line is taken from it, never retyped), plus bsdcompat/include.
# SOURCES_FILE=<file> compiles the listed files instead of the SOF groups. FINAL_ONLY=1 reuses the stubs of an earlier run; EXCLUDE='regex' drops sources (matched on the path under the Linux tree).
set -u
XK=${1:?xkpi dir}; FB=${2:?freebsd-src dir}; LX=${3:?linux tree}; shift 3; GROUPS_=${*:-core intel amd xtensa}
W=$PWD; case "$W" in */scratch/b8-sof|*/scratch/b8-sof-*) ;; *) echo "refusing: run from .../scratch/b8-sof or .../scratch/b8-sof-<name> (in $W)"; exit 2;; esac
SRC=$XK/cc.sh; [ -f "$SRC" ] || SRC=$XK/bsdcompat/ccsrc.sh
[ -f "$SRC" ] || { echo "need $XK/cc.sh or $XK/bsdcompat/ccsrc.sh"; exit 2; }
[ -d "$FB/sys/compat/linuxkpi/common/include" ] || { echo "no $FB/sys/compat/linuxkpi/common/include"; exit 2; }
S=$LX/sound/soc/sof; [ -d "$S" ] || { echo "no $S in the Linux tree (need a full tree with sound/soc/sof)"; exit 2; }
STUBS=$W/stubs
# ASoC-lite overlay (tools/census/asoc-lite): what Linux sound/soc/sof assumes and LinuxKPI + bsdcompat lack. It goes FIRST on the path, and
# its post header is the LAST -include. Rebuilt every run from the repo and a read-only copy of LinuxKPI's linux/device.h.
bash "$(dirname "$0")/asoc-lite/make-overlay.sh" "$FB" "$W/asoc-overlay" || { echo "ASoC-lite overlay could not be built; stopping."; exit 2; }
# which CONFIG option each compiled file needs, read from the tree's own Makefiles (printed, not guessed)
python3 "$(dirname "$0")/asoc-lite/kconfig-from-makefiles.py" "$S" "$W/asoc-overlay/include/nmx_kconfig.h" > kconfig-table.txt || { echo "kconfig-from-makefiles failed; stopping."; exit 2; }
head -1 kconfig-table.txt; grep -E "compress.c|hda-probes.c|sof-client.c|acp-probes.c" kconfig-table.txt
if [ "${FINAL_ONLY:-0}" = 1 ]; then [ -d "$STUBS" ] || { echo "FINAL_ONLY needs $STUBS"; exit 2; }; mkdir -p census.d
else rm -rf "$STUBS" census.d; mkdir -p "$STUBS" census.d; fi
# the real compile line with the output step replaced by -fsyntax-only, the drm-only amd.flags token removed, the 80-error cap lifted
# for the final pass (extra flags come last), a 60 s alarm per compile, and the stub dir last on the path
perl -pe 's/\$\(sed[^)]*amd\.flags[^)]*\)//; s/-c "\$src" -o .*$/-fsyntax-only -ferror-limit=0 -isystem \$NX_STUBS "\$src"/; s/^exec xcrun/exec perl -e "alarm 60; exec \@ARGV" xcrun/; s/-nostdinc/-nostdinc \$NX_PRE/' "$SRC" > cc-syntax.sh
grep -q -- '-fsyntax-only' cc-syntax.sh && ! grep -q -- 'amd\.flags\| -o ' cc-syntax.sh || { echo "rewrite of $SRC failed (no -fsyntax-only, or amd.flags / -o left):"; tail -4 cc-syntax.sh | cut -c1-200; exit 2; }
grep -q 'alarm 60' cc-syntax.sh || { echo "rewrite did not add the alarm (no 'exec xcrun' line in $SRC)"; exit 2; }
# the sound include dirs go FIRST on the path: an xkpi or LinuxKPI tree may carry its own sound/asound.h, which would otherwise win
export NX_PRE="-I$W/asoc-overlay/include -I$W/sndinc/d -I$W/sndinc/c -I$W/sndinc/a -I$W/sndinc/b"
export NMX_XKPI=$XK XKPI=$XK KPI=$(dirname "$FB") NX_STUBS=$STUBS
# ccsrc.sh finds LinuxKPI at $KPI/freebsd-src; point KPI at a dir that makes that true without writing into the FreeBSD tree
[ -e "$W/kpi/freebsd-src" ] || { mkdir -p "$W/kpi"; ln -s "$FB" "$W/kpi/freebsd-src"; }
export KPI=$W/kpi
# <sound/...> is the one in-tree header family the port must NOT stub: sound/sof/*.h (IPC structures), sound/soc.h and friends are real
# data and type definitions. Two scratch dirs expose only sound/ from include/ and include/uapi/ (never the rest of include/, which
# would shadow LinuxKPI's own linux/ headers).
mkdir -p "$W/sndinc/a" "$W/sndinc/b" "$W/sndinc/c"
rm -rf "$W/sndinc/d"; mkdir -p "$W/sndinc/d/linux"
[ -d "$LX/include/sound" ] || { echo "no $LX/include/sound (need a full Linux tree)"; exit 2; }
ln -sfn "$LX/include/sound" "$W/sndinc/a/sound"; ln -sfn "$LX/include/uapi/sound" "$W/sndinc/b/sound"
# in-tree include/sound/*.h does #include <uapi/sound/...> (and uapi/linux/...): c/uapi maps that prefix to include/uapi. Without it round 1 stubbed
# uapi/sound/asound.h EMPTY and every SNDRV_PCM_* was undeclared. c holds only the uapi name, so it cannot shadow LinuxKPI linux/.
ln -sfn "$LX/include/uapi" "$W/sndinc/c/uapi"
# Leaf headers taken from the Linux tree unchanged because they are pure definitions with no kernel machinery behind them: PCI ids and the
# SoundWire types. d holds ONLY these names, never the rest of include/linux/, so LinuxKPI's own linux/ headers still win everywhere else.
# include/trace is exposed whole (it holds only the trace/events headers): the real sof.h and sof_intel.h declare every trace_sof_* call
ln -sfn "$LX/include/trace" "$W/sndinc/d/trace"
for leaf in pci_ids.h soundwire timecounter.h; do
  [ -e "$LX/include/linux/$leaf" ] || { echo "no $LX/include/linux/$leaf (need a full Linux tree)"; exit 2; }
  ln -sfn "$LX/include/linux/$leaf" "$W/sndinc/d/linux/$leaf"
done
INC="-I$W/asoc-overlay/include -I$W/sndinc/d -I$W/sndinc/c -I$W/sndinc/a -I$W/sndinc/b -I$S -I$S/intel -I$S/amd -include $W/asoc-overlay/include/nmx_asoc_post.h"
cc_syntax() { local src=$1; shift; bash cc-syntax.sh "$src" "$@"; }
# controls. (1) a planted header is counted. (2) headers LinuxKPI itself provides resolve (0 file-not-found), so a blind compile line
# cannot read as "clean". (3) the planted header stops being reported once stubbed.
printf '#include <linux/nmx_planted_missing.h>\n' > control-missing.c
printf '#include <sound/sof.h>\n' > control-sound.c
printf '#include <sound/asound.h>\n' > control-asound.c
printf '#include <uapi/sound/asound.h>\nint nmx_pcm_probe = SNDRV_PCM_FORMAT_S16_LE;\n' > control-uapi.c
cc_syntax control-asound.c $INC -H > control-asound.log 2>&1; asound=$(grep -m1 'sound/asound.h$' control-asound.log | sed 's/^\.* //')
cc_syntax control-sound.c $INC > control-sound.log 2>&1; c4=$(grep -c "fatal error: 'sound/sof.h' file not found" control-sound.log)
cc_syntax control-missing.c > control-missing.log 2>&1; c1=$(grep -c "fatal error: 'linux/nmx_planted_missing.h' file not found" control-missing.log)
printf '#include <linux/mutex.h>\n#include <linux/slab.h>\n#include <linux/delay.h>\n#include <linux/firmware.h>\n#include <linux/pci.h>\n#include <linux/dma-mapping.h>\n' > control-kpi.c
c2=$(cc_syntax control-kpi.c > control-kpi.log 2>&1; grep -c "fatal error: .* file not found" control-kpi.log)
mkdir -p "$STUBS/linux"; : > "$STUBS/linux/nmx_planted_missing.h"
cc_syntax control-missing.c > control-planted.log 2>&1; c3=$(grep -c "fatal error: .* file not found" control-planted.log); rm -f "$STUBS/linux/nmx_planted_missing.h"
# macro defined by the real in-tree uapi header (preprocess only: whether LinuxKPI's linux/types.h has __bitwise is a census finding, not a control failure)
cc_syntax control-uapi.c $INC -dM -E > control-uapi.log 2>&1; c5=1; grep -q '#define SNDRV_PCM_FORMAT_S16_LE ' control-uapi.log && c5=0
cc_syntax control-uapi.c $INC -H -E -o /dev/null > control-uapi-chain.log 2>&1; uapi_hit=$(grep -m1 'uapi/sound/asound.h$' control-uapi-chain.log)
echo "uapi/sound/asound.h resolves and defines SNDRV_PCM_FORMAT_S16_LE: problems $c5 (want 0)"
echo "controls: planted header counted $c1 (want 1); LinuxKPI-provided headers file-not-found $c2 (want 0); planted after stubbing $c3 (want 0); <sound/asound.h> resolves to $asound; in-tree sound/sof.h resolves, not-found $c4 (want 0)"
# overlay control: each shared cause the 12-02 census found must now compile (one declaration per cause)
cat > control-overlay.c <<'OVL'
#include <linux/device.h>
#include <linux/notifier.h>
#include <linux/regmap.h>
#include <linux/timecounter.h>
#include <linux/auxiliary_bus.h>
#include <linux/dma-direction.h>
#include <linux/module.h>
#include <linux/export.h>
#include <linux/platform_device.h>
#define PCI_DEVICE_ID_INTEL_NMXTEST 0x1234
struct nmx_ticks_user { int ticks; };
static BLOCKING_NOTIFIER_HEAD(nmx_chain);
union nmx_flex { __DECLARE_FLEX_ARRAY(char, a); __DECLARE_FLEX_ARRAY(int, b); };
#if __BITS_PER_LONG != 64 || __BYTE_ORDER != __LITTLE_ENDIAN
#error endian/bits not integers
#endif
__kernel_pid_t nmx_pid; __kernel_off_t nmx_off; acpi_handle nmx_ah;
struct nmx_pci_id { unsigned int vendor, device, subvendor, subdevice; unsigned long driver_data; };
static const struct nmx_pci_id nmx_ids[] = { { PCI_DEVICE_DATA(INTEL, NMXTEST, 0) } };
static u64 nmx_rd_c(const struct cyclecounter *cc) { (void)cc; return 5; }   /* 6.14: read takes a const cyclecounter */
static u64 nmx_rd_n(struct cyclecounter *cc) { (void)cc; return 5; }         /* 7.3: it does not */
static const struct cyclecounter nmx_cc = { .read = _Generic(((struct cyclecounter *)0)->read, u64 (*)(const struct cyclecounter *): nmx_rd_c, default: nmx_rd_n), .mask = ~0ULL, .mult = 1, .shift = 0 };
typedef int __bitwise nmx_bw_t;
static void nmx_mask(struct irq_data *d) { (void)d; }
static struct irq_chip nmx_ic = { .name = "nmx", .irq_mask = nmx_mask, .irq_unmask = nmx_mask, .irq_ack = nmx_mask };
int nmx_force = (int __force)0;
int nmx_sym;
EXPORT_SYMBOL_NS(nmx_sym, "SND_SOC_SOF_INTEL_HDA_COMMON");
EXPORT_SYMBOL_NS_GPL(nmx_sym, "SND_SOC_SOF_INTEL_HDA_COMMON");
MODULE_IMPORT_NS("SND_SOC_SOF_INTEL_HDA_COMMON");
static const struct auxiliary_device_id nmx_aux_ids[] = { { .name = "x.y" }, {} };
MODULE_DEVICE_TABLE(auxiliary, nmx_aux_ids);
MODULE_DEVICE_TABLE(acpi, nmx_aux_ids);
MODULE_DEVICE_TABLE(of, nmx_aux_ids);
static struct auxiliary_driver nmx_adrv;
module_auxiliary_driver(nmx_adrv);
static struct platform_driver nmx_pdrv;
module_platform_driver(nmx_pdrv);
struct auxiliary_device nmx_adev; enum dma_data_direction nmx_dir = DMA_BIDIRECTIONAL;
int nmx_overlay_use(struct device *d, struct regmap *m)
{
	struct timecounter tc;

	timecounter_init(&tc, &nmx_cc, 0);
	return d->platform_data != 0 || d->of_node != 0 || devm_kstrdup(d, "x", 0) != 0 || regcache_sync(m) ||
	       regcache_sync_region(m, 0, 4) || timecounter_read(&tc) != 0 || nmx_adev.id || nmx_ids[0].vendor != PCI_VENDOR_ID_INTEL ||
	       auxiliary_device_init(&nmx_adev) || nmx_dir;
}
OVL
cc_syntax control-overlay.c $INC > control-overlay.log 2>&1; c6=$(grep -cE ': error:|fatal error:' control-overlay.log)
# second overlay control (fatal since the 12-02 65/95 run proved it clean): the causes found on the 12-02 51/95 run (module_param charp, KBUILD_MODNAME, file->f_path, soc dobj,
# pm_runtime_idle, debugfs_file_put). A failure stops the census with its first errors, like the first one.
cat > control-overlay2.c <<'OVL'
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/pm_runtime.h>
#include <linux/debugfs.h>
#include <linux/platform_device.h>
#include <linux/tracepoint.h>
#include <linux/fs.h>
#include <linux/wait.h>
static void nmx_we(wait_queue_entry_t *e, struct task_struct *t) { init_waitqueue_entry(e, t); }
static char *nmx_name; static int nmx_n; static bool nmx_b;
module_param(nmx_name, charp, 0444);
module_param_named(nmx_alias, nmx_n, int, 0644);
module_param(nmx_b, bool, 0444);
MODULE_PARM_DESC(nmx_name, "a string");
#ifndef CONFIG_SND_SOC_TOPOLOGY
#error CONFIG_SND_SOC_TOPOLOGY not set
#endif
static const char *nmx_mod = KBUILD_MODNAME;
static long nmx_w(char *b, loff_t *pp, const char *u) { return simple_write_to_buffer(b, 8, pp, u, 4); }
static int nmx_sus(struct device *d) { (void)d; return 0; }
static const struct dev_pm_ops nmx_pm = { SET_SYSTEM_SLEEP_PM_OPS(nmx_sus, nmx_sus) SET_RUNTIME_PM_OPS(nmx_sus, nmx_sus, nmx_sus) };
static const struct dev_pm_ops nmx_pm2 = { SYSTEM_SLEEP_PM_OPS(nmx_sus, nmx_sus) RUNTIME_PM_OPS(nmx_sus, nmx_sus, nmx_sus) };   /* the Linux form (sof-pci-dev.c): the macros carry the commas */
static const int nmx_c1 = PLATFORM_DEVID_NONE, nmx_c2 = ESTRPIPE;
static bool nmx_act(struct device *d) { return pm_runtime_active(d); }
MODULE_ALIAS("platform:nmx");
MODULE_SOFTDEP("pre: snd_nmx");
EXPORT_TRACEPOINT_SYMBOL(nmx_none);
static const struct acpi_device_id nmx_acpi[] = { { "NMX0001", 1 }, {} };
static const struct acpi_device_id *nmx_am(struct device *d) { return acpi_match_device(nmx_acpi, d); }
static int nmx_probe(struct platform_device *p) { struct resource *r = platform_get_resource(p, IORESOURCE_MEM, 0); return r ? (int)resource_size(r) : 0; }
static struct platform_driver nmx_pd = { .probe = nmx_probe, .driver = { .name = "nmx", .acpi_match_table = nmx_acpi } };
static int nmx_reg(struct device *d) { struct platform_device *c = platform_device_register_data(d, "nmx", PLATFORM_DEVID_NONE, 0, 0); return dma_coerce_mask_and_coherent(d, ~0ULL) || c != 0; }
static struct dentry *nmx_dentry_of(struct linux_file *f) { return f->f_path.dentry; }
static int nmx_pm_use(struct device *d, struct dentry *e) { debugfs_file_put(e); return pm_runtime_idle(d) || nmx_dentry_of(0) != e || debugfs_file_get(e); }
OVL
cc_syntax control-overlay2.c $INC > control-overlay2.log 2>&1; c8=$(grep -cE ': error:|fatal error:' control-overlay2.log)
# third control, NON-fatal: the real include/trace/events/sof.h through the tracepoint overlay. It pulls sof-audio.h, so any error in it may
# be a real census finding, not an overlay fault; it must not stop the run.
cat > control-overlay3.c <<'OVL'
#include <linux/tracepoint.h>
#include <trace/events/sof.h>
static int nmx_trace_use(struct snd_sof_widget *w) { trace_sof_widget_setup(w); return trace_sof_widget_setup_enabled(); }
OVL
# overlay3 runs after the stub rounds (it tests the tracepoint overlay, not header coverage); see below
echo "overlay2 control (module_param, KBUILD_MODNAME, f_path, PM ops, platform glue, ACPI ids): errors $c8 (want 0)"
# leaf headers: real files from the Linux tree must be found and must not be empty stubs. Only "file not found" and the path matter here;
# whatever else they need from LinuxKPI is a census finding, not a control failure.
printf '#include <linux/pci_ids.h>\n#include <linux/soundwire/sdw_intel.h>\n#include <linux/soundwire/sdw_amd.h>\n' > control-leaf.c
cc_syntax control-leaf.c $INC -H > control-leaf.log 2>&1
c7=$(grep -cE "fatal error: '(linux/pci_ids.h|linux/soundwire/[a-z_]+.h)' file not found" control-leaf.log)
leaf_hit=$(grep -c "sndinc/d/linux/soundwire/sdw_intel.h$" control-leaf.log)
echo "leaf headers (pci_ids, soundwire): file-not-found $c7 (want 0), sdw_intel.h taken from the Linux tree $leaf_hit (want 1)"
echo "ASoC-lite overlay control (module macros, platform_data, of_node, devm_kstrdup, blocking notifier, regcache_sync, flex array, endian macros, ticks): errors $c6 (want 0)"
fail=""
[ "$c6" != 0 ] && fail=control-overlay.log
[ -z "$fail" ] && [ "$c8" != 0 ] && fail=control-overlay2.log
[ -z "$fail" ] && { [ "$c7" != 0 ] || [ "$leaf_hit" != 1 ]; } && fail=control-leaf.log
[ "$c5" != 0 ] && fail="control-uapi.log (SNDRV_PCM_FORMAT_S16_LE not defined)"
[ -z "$fail" ] && [ -z "$uapi_hit" ] && fail="control-uapi-chain.log (uapi/sound/asound.h not in the include chain)"
[ -z "$fail" ] && [ "$c1" != 1 ] && fail=control-missing.log
[ -z "$fail" ] && [ "$c2" != 0 ] && fail=control-kpi.log
[ -z "$fail" ] && [ "$c3" != 0 ] && fail=control-planted.log
[ -z "$fail" ] && [ "$c4" != 0 ] && fail=control-sound.log
[ -z "$fail" ] && [ "${asound##*/sndinc/a/sound/asound.h}" != "" ] && [ "${asound##*/sndinc/b/sound/asound.h}" != "" ] && fail="control-asound.log (asound.h resolved to $asound)"
if [ -n "$fail" ] || [ "$c1" != 1 ] || [ "$c2" != 0 ] || [ "$c3" != 0 ] || [ "$c4" != 0 ] || { [ "${asound##*/sndinc/a/sound/asound.h}" != "" ] && [ "${asound##*/sndinc/b/sound/asound.h}" != "" ]; }; then echo "control failed: $fail; stopping. first error lines:"; grep -m3 -E "error:|fatal" "$W/${fail%% *}" | cut -c1-240; exit 3; fi
list_sources() {
  # SOURCES_FILE=<file>: compile exactly the paths in that file (absolute, under the Linux tree) instead of the SOF groups (asoc-closure.sh)
  if [ -n "${SOURCES_FILE:-}" ]; then grep -Ev "${EXCLUDE:-^$}" "$SOURCES_FILE" | sort -u; return; fi
  for g in $GROUPS_; do case $g in
    core)  find "$S" -maxdepth 1 -name '*.c';;
    intel) find "$S/intel" -maxdepth 1 -name '*.c';;
    amd)   find "$S/amd" -maxdepth 1 -name '*.c';;
    xtensa) find "$S/xtensa" -maxdepth 1 -name '*.c';;
    *) echo "unknown group $g" >&2;; esac; done | grep -Ev "${EXCLUDE:-^$}" | sort -u
}
echo "groups: $GROUPS_ ; sources: $(list_sources | wc -l | tr -d ' ')"
[ "$(list_sources | wc -l | tr -d ' ')" -gt 0 ] || { echo "no sources found"; exit 2; }
if [ "${FINAL_ONLY:-0}" != 1 ]; then
list_sources > todo.txt; : > missing-all.txt; round=0
while [ $round -lt 10 ] && [ -s todo.txt ]; do
  round=$((round+1)); mkdir -p census.d/r$round; : > next.txt; new=0
  while read -r f; do
    b=$(echo "${f#$LX/}" | tr '/' '_')
    cc_syntax "$f" $INC > census.d/r$round/$b.log 2>&1
    h=$(grep -m1 "fatal error: .* file not found" census.d/r$round/$b.log | sed -E "s/.*fatal error: '([^']*)'.*/\1/")
    if [ -n "$h" ]; then
      echo "$f" >> next.txt
      echo "r$round $h <- $(grep -m1 "fatal error: .* file not found" census.d/r$round/$b.log | cut -d: -f1) (from ${f#$LX/})" >> missing-all.txt
      if [ ! -e "$STUBS/$h" ]; then mkdir -p "$STUBS/$(dirname "$h")"; : > "$STUBS/$h"; new=$((new+1)); fi
    else rm -f census.d/r$round/$b.log; fi
  done < todo.txt
  echo "round $round: $(wc -l < next.txt | tr -d ' ') files still missing a header, $new new headers stubbed"
  mv next.txt todo.txt
  [ $new -eq 0 ] && break
done
[ -s todo.txt ] && echo "NOT CONVERGED after $round rounds: $(wc -l < todo.txt | tr -d ' ') files still failing; the list below is a floor"
echo "FULL missing header list (files whose first missing header it was, in the round found):"
awk '{print $2}' missing-all.txt | sort | uniq -c | sort -rn | head -150
echo "by prefix (sound/ = the ASoC-lite surface; sound/sof/ = IPC headers that are plain data and can be taken as they are):"
awk '{print $2}' missing-all.txt | sort -u | sed -E 's#^([^/]+/[^/]+)/.*#\1/#; s#^([^/]+)$#(top)#' | sort | uniq -c | sort -rn | head -20
echo "missing headers: in the Linux tree include/ (copyable or shimmable) vs not there:"
for h in $(awk '{print $2}' missing-all.txt | sort -u); do
  if [ -f "$LX/include/$h" ]; then echo "  in-tree     $h"; else echo "  NOT-in-tree $h"; fi
done | sort | head -250
# a stub under uapi/ or sound/ hides real type definitions (the 12-02 SOF miscount): refuse to report numbers if one exists
bad=$(cd "$STUBS" && find uapi sound -type f 2>/dev/null | head -5)
[ -z "$bad" ] || { echo "STUB CONTROL FAILED: stubs under uapi/ or sound/ hide real headers:"; echo "$bad"; exit 3; }
echo "stub control: no stub under uapi/ or sound/ (planted one is caught by the same find)"
echo "logs with the include chains: $W/census.d/r*/ ; every stub: find $STUBS -type f"
fi
# overlay3 control: the real trace/events/sof.h through the tracepoint overlay, with exactly the include dirs and stubs the files get. Fatal.
# The control tests the tracepoint overlay, not header coverage: a header the sources already needed is stubbed by the rounds above, but one only
# the control's own include chain reaches (e.g. linux/lockdep_types.h through soundwire/sdw.h) is not, so it gets the same stub treatment here
# (never under uapi/ or sound/, which must stay real; the stub-control find below still guards that).
for _i in 1 2 3 4 5 6 7 8; do
  cc_syntax control-overlay3.c $INC > control-overlay3.log 2>&1
  h=$(grep -m1 "fatal error: .* file not found" control-overlay3.log | sed -E "s/.*fatal error: '([^']*)'.*/\1/")
  case "$h" in ""|uapi/*|sound/*) break;; esac
  [ -e "$STUBS/$h" ] && break
  mkdir -p "$STUBS/$(dirname "$h")"; : > "$STUBS/$h"; echo "overlay3 control: stubbed $h"
done
c9=$(grep -cE ': error:|fatal error:' control-overlay3.log)
echo "overlay3 control (trace_sof_widget_setup via the real trace/events/sof.h, stubs in place): errors $c9 (want 0)"
if [ "$c9" != 0 ]; then grep -E ': error:|fatal error:' control-overlay3.log | head -3 | cut -c1-200; echo "control failed: control-overlay3.log"; exit 3; fi
list_sources > todo.txt
rm -rf census.d/final; mkdir -p census.d/final; : > final-errors.txt; clean=0; bad=0; total=0
while read -r f; do
  total=$((total+1)); b=$(echo "${f#$LX/}" | tr '/' '_')
  cc_syntax "$f" $INC > census.d/final/$b.log 2>&1
  if grep -qE ": error:|fatal error:" census.d/final/$b.log; then
    bad=$((bad+1)); grep -E ": error:|fatal error:" census.d/final/$b.log | sed -E "s#^[^ ]*: (fatal )?error: ##" | sort -u | sed "s#\$# [${f#$LX/}]#" >> final-errors.txt
  else clean=$((clean+1)); rm -f census.d/final/$b.log; fi
done < todo.txt
echo "FINAL PASS (all $total files, every stub in place): clean $clean, with errors $bad"
echo "top 40 error messages (files hit, message). Empty stubs hide real types: 'unknown type name' / 'undeclared' lines are what LinuxKPI + the ASoC-lite must supply:"
sed -E 's/ \[[^]]*\]$//' final-errors.txt | sort | uniq -c | sort -rn | head -40 | cut -c1-200
echo "unknown type names (the ASoC types the port needs, most used first):"
grep -oE "unknown type name '[^']+'" final-errors.txt | sort | uniq -c | sort -rn | head -40
echo "files with the most distinct errors:"
sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort | uniq -c | sort -rn | head -10
cc_syntax control-kpi.c > control-kpi-final.log 2>&1
echo "LinuxKPI control with stubs, error lines: $(grep -cE ': error:|fatal error:' control-kpi-final.log) (want 0)"
echo "logs: $W/census.d/final/ ; list: $W/final-errors.txt"
# OBJ_OUT=<dir>: also compile every source to an object with the same line (stubs in place) for sof-link-census.sh. Path under the Linux tree
# with / as _ is the object name.
if [ -n "${OBJ_OUT:-}" ]; then
  perl -pe 's/-fsyntax-only -ferror-limit=0/-c -ferror-limit=0 -o "\${NMX_OBJ:?}"/; s/alarm 60/alarm 240/' cc-syntax.sh > cc-obj.sh
  grep -q 'NMX_OBJ' cc-obj.sh && ! grep -q -- '-fsyntax-only' cc-obj.sh || { echo "rewrite of cc-syntax.sh into cc-obj.sh failed"; exit 2; }
  mkdir -p "$OBJ_OUT"; rm -f "$OBJ_OUT"/*.o; oc=0; ob=0
  while read -r f; do
    o="$OBJ_OUT/$(echo "${f#$LX/}" | tr '/' '_' | sed 's/\.c$/.o/')"
    if NMX_OBJ=$o bash cc-obj.sh "$f" $INC > "census.d/obj-$(basename "$o").log" 2>&1; then oc=$((oc+1)); else ob=$((ob+1)); rm -f "$o"; fi
  done < todo.txt
  echo "objects: $oc compiled, $ob failed -> $OBJ_OUT"
fi
