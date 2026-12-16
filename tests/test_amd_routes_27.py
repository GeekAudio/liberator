"""AMD graphics on macOS 27: every family lands on a defined graphics path, and the staging and the start report say
what that path gives.

Polaris (RX 4xx/5xx): the start reports of machines that never reached an accelerated desktop on Beta 10/11 listed no
NullMoth audio driver, which the apple package links into the same auxiliary collection as Apple's AMD drivers, so
that collection never loaded; the package placed no loader for it until install-apple.sh placed the kit's own. The arms
replay those machines' display ids through Golden Gate's routing (they stage on the apple path) and their driver
listing through the start report (the report now says "unknown", not "nvidia", and names Apple's AMD drivers once they
load). The loader itself is tested in tests/test_apple_path_loader.py.

Golden Gate's functions run in bash from the script's own text with Apple's accelerated id list as p1401/amd_gpu.py
records it from macOS 26.7.1. Nothing outside a temporary folder is read or written."""
import os
import pathlib
import shlex
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from p1401 import amd_gpu  # noqa: E402
from tests import test_kepler_27 as kp  # noqa: E402  (gg runs Golden Gate's functions from the script's text)

BRINGUP = ROOT / "kit/system/bringup"
# what Apple's AMD accelerators in macOS 26 match: the list a PC's Tahoe gives apple_graphics_ids
TAHOE_AMD = " ".join("1002:%04X" % d for d in sorted(amd_gpu.APPLE_ACCEL_IDS))


def stage(displays, appleids=TAHOE_AMD, extra=""):
    out = kp.gg('stage_path; echo "GFX=$GFX"', env=f'GPUS=""; DISPLAYS="{displays}"; APPLEIDS="{appleids}"; {extra}')
    return out.strip().splitlines()[-1]


def listing(*kexts):
    """A kmutil showloaded listing of (bundle id, version)."""
    rows = ["Index Refs Address            Size       Wired      Name (Version) UUID <Linked Against>"]
    for i, (bid, ver) in enumerate(kexts):
        rows.append(f"  {100 + i}    0 0xffffff7f8{i:07x} 0x1000     0x1000     {bid} ({ver}) "
                    f"11111111-2222-3333-4444-{i:012d} <5>")
    return "\n".join(rows) + "\n"


def report_fn(body, stdin="", env=None):
    src = shlex.quote(str(BRINGUP / "start-report.sh"))
    fns = "".join('eval "$(sed -n \'/^%s() {/,/^}/p\' %s)"; ' % (f, src) for f in ("graphics_kexts", "graphics_path_now"))
    e = dict(os.environ, **(env or {}))
    return subprocess.run(["/bin/bash", "-c", fns + body], input=stdin, capture_output=True, text=True, env=e,
                          timeout=30).stdout.strip()


# the field machines' display ids: three cards alone and one beside Comet Lake graphics
POLARIS_FIELD = ["1002:67C7", "1002:67DF", "1002:67EF 8086:9BC8", "8086:9BC8 1002:67EF"]
# what those reports listed: NullMoth's clock driver (injected at boot) and nothing from the auxiliary collection
FIELD_LOADED = listing(("com.apple.kpi.bsd", "27.2.0"), ("com.nullmoth.NMXRTC", "1.0.0"))
POLARIS_LOADED = listing(("com.apple.kext.AMDSupport", "5.0.4"), ("com.apple.kext.AMD9500Controller", "5.0.4"),
                         ("com.apple.kext.AMDFramebuffer", "5.0.4"), ("com.apple.kext.AMDRadeonX4000", "5.0.4"),
                         ("com.apple.kext.AMDRadeonX4000HWServices", "5.0.4"), ("com.nullmoth.NMXAudio", "1.0"))


class Polaris(unittest.TestCase):
    def test_every_field_shape_stages_on_the_apple_path(self):
        for d in POLARIS_FIELD:
            self.assertEqual(stage(d), "GFX=apple", d)

    def test_every_polaris_id_apple_accelerates_stages_on_the_apple_path(self):
        ids = [d for d in amd_gpu.APPLE_ACCEL_IDS if 0x67C0 <= d <= 0x67FF]
        self.assertEqual(len(ids), 21, "Apple's X4000 matches 21 Polaris ids in macOS 26.7.1")
        for d in ids:
            self.assertEqual(stage("1002:%04X" % d), "GFX=apple", "%04X" % d)

    def test_negative_a_tahoe_without_apples_amd_drivers_stages_on_the_test_path(self):
        self.assertEqual(stage("1002:67DF", appleids="8086:9BC8"), "GFX=test")

    def test_the_field_listing_reads_as_no_known_path_and_no_graphics_driver(self):
        self.assertEqual(report_fn('graphics_path_now "com.nullmoth.NMXRTC"', env={"GFXPATH": "/nonexistent/gp"}),
                         "unknown", "these reports said nvidia on a PC with no NVIDIA card")
        self.assertEqual(report_fn("graphics_kexts", FIELD_LOADED), "")

    def test_once_the_collection_loads_every_apple_polaris_driver_is_named(self):
        out = report_fn("graphics_kexts", POLARIS_LOADED)
        for k in ("AMDSupport", "AMD9500Controller", "AMDFramebuffer", "AMDRadeonX4000 ", "AMDRadeonX4000HWServices"):
            self.assertIn("com.apple.kext." + k.strip(), out, k)
        self.assertNotIn("NMXAudio", out, "NullMoth's own stay in their own field")

    def test_the_apple_package_writes_its_path_so_the_report_names_it(self):
        ia = (ROOT / "kit/driver_apple/install-apple.sh").read_text()
        self.assertIn("printf 'apple\\n' > \"$WORK/gp\" && put \"$WORK/gp\" \"$DATA/Library/NullMoth/bringup/graphics-path\"", ia)


def first_desktop(path, metal, nvload="", gate=""):
    """start-report.sh main on a start whose wait ended on a steady desktop; returns the first-desktop JSON."""
    import json
    import tempfile
    d = tempfile.mkdtemp(prefix="amdfd-")
    os.makedirs(os.path.join(d, "r"))
    os.makedirs(os.path.join(d, "log"))
    open(os.path.join(d, "r", "consent"), "w").close()
    open(os.path.join(d, "log", "nullmoth-nvload.log"), "w").write("")
    open(os.path.join(d, "log", "nullmoth-ws-gate.log"), "w").write("")
    pvars = " ".join(f"{v}=0;" for v in ("P_AUDIO", "P_CHIP", "P_CORES", "P_CPU", "P_FAMILY", "P_GFX", "P_GPUS", "P_GUARD",
                                          "P_KEXTS", "P_KIT", "P_MACHINE", "P_MEM_GB", "P_MODEL", "P_MODES", "P_NET",
                                          "P_NVINTR", "P_OS", "P_PCIMSG", "P_STOPS", "P_VENDOR"))
    # nvload's and the gate's lines are written after main counts the logs' length, as they are written during the start
    script = (f'source {shlex.quote(str(BRINGUP / "start-report.sh"))}; boot_sec() {{ echo 1; }}; send_queue() {{ :; }}; '
              f'queue_add() {{ cp "$1" "{d}/$2"; }}; '
              f'wait_healthy() {{ printf "%s" {shlex.quote(gate)} >> "{d}/log/nullmoth-ws-gate.log"; '
              f'printf "%s" {shlex.quote(nvload)} >> "{d}/log/nullmoth-nvload.log"; echo 160; }}; '
              f'pc_facts() {{ {pvars} P_PATH={path}; P_METAL={shlex.quote(metal)}; P_MEM_GB=32; }}; main')
    env = dict(os.environ, NM_REPORT_DIR=os.path.join(d, "r"), NM_VARLOG=os.path.join(d, "log"),
               NM_REPORT_LOG=os.path.join(d, "report.log"), NM_GFXPATH=os.path.join(d, "gp"),
               NM_PIPE_FINAL=os.path.join(d, "pipe"))
    r = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, env=env, timeout=60)
    try:
        return json.load(open(os.path.join(d, "first-desktop.json")))
    except OSError:
        raise AssertionError(r.stderr)
    finally:
        subprocess.run(["/bin/rm", "-rf", d])


def caveat(gfx, displays, linkfallback=0, appleids=TAHOE_AMD, extra=""):
    return kp.gg(f'GFX={gfx}; LINKFALLBACK={linkfallback}; graphics_path_caveat',
                 env=f'DISPLAYS="{displays}"; APPLEIDS="{appleids}"\n{extra}\n'
                 + lg_funcs("amd_apple_native", "amd_plugin_kind", "graphics_path_caveat"))


def lg_funcs(*names):
    return "".join(kp.lg.gg_func(n) for n in names)


GATE_APPLE = "2026-12-13 10:00:04 accelerator after ~4 s - starting WindowServer on it\n"


class Navi2x(unittest.TestCase):
    """A Navi 23 on the apple path reached a Metal 3 desktop and its report still read "healthy": false with no verdict,
    because only nvload writes HEALTHY and nvload does nothing on Apple's or the test graphics."""

    def test_a_steady_desktop_on_apples_graphics_is_reported_healthy_and_says_how_it_was_judged(self):
        js = first_desktop("apple", "Metal 3", gate=GATE_APPLE)
        self.assertIs(js["healthy"], True)
        self.assertIn("WindowServer steady under a logged-in user (apple path, Metal: Metal 3)", js["verdict"])
        self.assertIn("accelerator after ~4 s", js["verdict"], "the gate's last word rides along")
        self.assertEqual(js["window_server_starts"], 1, "the apple path's start line is counted")

    def test_a_steady_desktop_on_the_test_path_without_metal_says_so(self):
        js = first_desktop("test", "")
        self.assertIs(js["healthy"], True)
        self.assertIn("(test path, Metal: none)", js["verdict"])

    def test_control_an_nvidia_healthy_verdict_is_kept_as_nvload_wrote_it(self):
        line = "HEALTHY: WindowServer 100 steady, frames through our pipe 9 (fail 0); async flip on"
        js = first_desktop("nvidia", "Metal 4", nvload="2026-12-13 10:00:00 " + line + "\n")
        self.assertEqual(js["verdict"], line)
        self.assertIs(js["healthy"], True)

    def test_every_apple_accelerated_navi_21_and_23_id_stages_on_the_apple_path(self):
        for d in sorted(amd_gpu.APPLE_ACCEL_IDS):
            if 0x73A0 <= d <= 0x73FF:
                self.assertEqual(stage("1002:%04X" % d), "GFX=apple", "%04X" % d)

    def test_a_card_apples_drivers_cover_on_the_test_path_is_told_it_gets_the_firmware_display(self):
        out = caveat("test", "1002:73FF", linkfallback=1)
        self.assertIn("do not link against macOS 27.2", out)
        self.assertIn("firmware's display without acceleration", out)
        self.assertIn("none of Apple's drivers for this AMD card", caveat("test", "1002:73FF"))

    def test_negative_navi_22_and_24_keep_the_plain_test_driver_sentence(self):
        for d in ("1002:73DF", "1002:743F"):
            out = caveat("test", d)
            self.assertIn("no card the NullMoth driver supports", out, d)
            self.assertNotIn("firmware's display", out, d)

    def test_the_apple_native_list_is_the_one_the_test_driver_leaves_to_apple(self):
        # NMXGPU's apple_native_ids = Apple's accelerated ids + the Navi ids Apple gives a framebuffer only
        want = set(amd_gpu.APPLE_ACCEL_IDS) | {0x7362, 0x73A0, 0x73AE, 0x73AF}
        out = kp.gg('for i in $(seq 26112 32767); do d=$(printf "1002:%04X" "$i"); amd_apple_native "$d" && echo "$d"; done',
                    env=lg_funcs("amd_apple_native"))
        got = {int(x[5:], 16) for x in out.split()}
        self.assertEqual(got, want)
        safe = pathlib.Path.home() / "Work/nullmoth/nmx/xkpi/override/amd/nmx_amdgpu_safe.c"
        if safe.is_file():   # the driver's own list, when its tree is beside this one
            import re
            text = safe.read_text()
            body = text[text.index("apple_native_ids[] = {"):]
            body = body[:body.index("};")]
            self.assertEqual({int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{4})", body)}, want)


class Rdna4(unittest.TestCase):
    """RX 9000 cards have no macOS 27 driver from Apple or NullMoth; 1401's route (AMDRadeonRDNA4) stops at macOS 26 and the
    only macOS 27 one is a third-party package. Golden Gate names the card and that package, on either path it stages."""

    def test_an_rx_9070_alone_stages_on_the_test_path_and_is_told_what_exists(self):
        self.assertEqual(stage("1002:7550"), "GFX=test")
        out = caveat("test", "1002:7550")
        self.assertIn("no driver for this RX 9000 card from Apple or NullMoth", out)
        self.assertIn("github.com/ekremx25/9070XT-Hackintosh-macOS27", out)
        self.assertIn("not checked by NullMoth", out)
        self.assertNotIn("no card the NullMoth driver supports", out)

    def test_an_rx_9070_accelerated_by_the_plugin_in_macos_26_is_told_the_plugin_stays_behind(self):
        ids = TAHOE_AMD + " 1002:7550"          # accelerated_ids lists a chip the plug-in's accelerator runs
        self.assertEqual(stage("1002:7550", appleids=ids), "GFX=apple")
        out = caveat("apple", "1002:7550", appleids=ids)
        self.assertIn("AMDRadeonRDNA4 plug-in, which does not run on macOS 27", out)
        self.assertIn("github.com/ekremx25/9070XT-Hackintosh-macOS27", out)

    def test_control_beside_a_card_apple_drives_the_apple_sentence_stays(self):
        out = caveat("apple", "1002:7550 1002:67DF", appleids=TAHOE_AMD + " 1002:7550")
        self.assertIn("Apple's own graphics drivers", out)
        self.assertNotIn("AMDRadeonRDNA4", out)

    # A kit that carries the community RDNA4 driver (driver_rdna4) drives the card itself.
    HAS = 'KHAS="driver_rdna4.dir"'

    def test_with_the_rdna4_package_in_the_kit_an_rx_9070_stages_on_the_apple_path_whatever_macos_26_runs(self):
        self.assertEqual(stage("1002:7550", extra=self.HAS), "GFX=apple")
        self.assertEqual(stage("1002:7590", appleids="", extra=self.HAS), "GFX=apple")       # RX 9060 XT, bare macOS 26
        # an RX 9000 id the package's kexts do not match is not given the package
        self.assertNotEqual(stage("1002:7558", appleids="", extra=self.HAS), "GFX=apple")
        self.assertEqual(stage("1002:7550 8086:3E92", extra=self.HAS), "GFX=apple")          # beside built-in graphics

    def test_with_the_package_the_sentence_says_whose_driver_it_is_and_no_longer_points_elsewhere(self):
        out = caveat("apple", "1002:7550", extra=self.HAS)
        self.assertIn("the RDNA4 driver for Radeon RX 9000 cards that this kit carries", out)
        self.assertIn("not written by NullMoth", out)
        self.assertNotIn("github.com", out)

    def test_beside_ryzen_graphics_listed_first_the_sentence_is_still_the_packages(self):
        out = caveat("apple", "1002:164E 1002:7550", extra=self.HAS)
        self.assertIn("the RDNA4 driver for Radeon RX 9000 cards that this kit carries", out)
        self.assertNotIn("processor graphics", out)

    def test_control_without_the_package_the_same_card_keeps_the_test_path_and_the_old_sentence(self):
        self.assertEqual(stage("1002:7550"), "GFX=test")
        self.assertIn("github.com/ekremx25", caveat("test", "1002:7550"))

    def test_negative_the_package_changes_nothing_for_other_cards(self):
        self.assertEqual(stage("1002:744C", extra=self.HAS), "GFX=test")                      # RX 7900: no RDNA4 card
        self.assertEqual(stage("1002:67DF", extra=self.HAS), "GFX=apple")                     # Polaris: Apple's own driver
        self.assertNotIn("RDNA4 driver", caveat("apple", "1002:67DF", extra=self.HAS))

    def test_the_cards_start_up_driver_goes_only_to_a_machine_that_gets_the_package(self):
        funcs = lg_funcs("not_for_this") + ('in_kit_list() { case "$1:$2" in only.rdna4:Navi48Bringup27.kext) return 0;; esac; return 1; }\n'
                                           'intel_all_nometal() { return 1; }; EFIKIND=pc; HYBRID=0\n')
        def left_out(gfx, displays, extra=""):
            out = kp.gg(f'GFX={gfx}; not_for_this Navi48Bringup27.kext && echo LEFT-OUT || echo KEPT',
                        env=f'DISPLAYS="{displays}"\n{extra}\n' + funcs)
            return out.strip().splitlines()[-1]
        self.assertEqual(left_out("apple", "1002:7550", self.HAS), "KEPT")
        self.assertEqual(left_out("apple", "1002:67DF", self.HAS), "LEFT-OUT")
        self.assertEqual(left_out("nvidia", "1002:7550", self.HAS), "LEFT-OUT")
        self.assertEqual(left_out("test", "1002:7550"), "LEFT-OUT")

    def test_negative_an_rx_7000_is_not_taken_for_an_rx_9000(self):
        for d in ("1002:744C", "1002:7480", "1002:754F", "1002:75B0"):
            self.assertNotIn("RX 9000", caveat("test", d), d)

    def test_the_ranges_are_amd_gpus_rdna4_ranges_and_cover_1401s_cards(self):
        out = kp.gg('for i in $(seq 29696 30719); do d=$(printf "1002:%04X" "$i"); amd_plugin_kind "$d" >/dev/null && echo "$d"; done',
                    env=lg_funcs("amd_plugin_kind"))
        got = {int(x[5:], 16) for x in out.split()}
        want = {d for lo, hi, _, path in amd_gpu._RANGES if path == amd_gpu.RDNA4 for d in range(lo, hi + 1)}
        self.assertEqual(got, want)
        from p1401 import amd_rdna4
        self.assertLessEqual({int(i[5:], 16) for i in amd_rdna4.NAVI48_IDS + amd_rdna4.NAVI44_IDS}, got)


class Apu(unittest.TestCase):
    """Ryzen processor graphics run accelerated on macOS 26 only through NootedRed. The one accelerated macOS 27 desktop
    reported was built by hand from a customised NootedRed, five macOS 15 AMD kernel drivers and the user's own Metal
    adapters; NullMoth has neither that NootedRed nor those adapters, so the staging says what macOS 27 will give."""

    def test_a_ryzen_laptop_tahoe_accelerates_through_a_plugin_stages_apple_and_is_told_the_plugin_is_theirs_to_turn_on(self):
        ids = TAHOE_AMD + " 1002:164C"
        self.assertEqual(stage("1002:164C", appleids=ids), "GFX=apple")
        out = caveat("apple", "1002:164C", appleids=ids)
        self.assertIn("through a plug-in you installed yourself", out)
        self.assertIn("neither provides nor checks that plug-in", out)
        self.assertIn("stays off on macOS 27 until you turn it on", out)
        self.assertIn("firmware's display without acceleration", out)
        self.assertNotIn("NootedRed", out)                      # NullMoth names no plug-in it may not carry

    def test_a_ryzen_laptop_without_the_plugin_stages_test_and_is_told_so(self):
        self.assertEqual(stage("1002:1681"), "GFX=test")
        out = caveat("test", "1002:1681")
        self.assertIn("no driver for this AMD processor graphics", out)
        self.assertNotIn("no card the NullMoth driver supports", out)

    def test_control_a_ryzen_desktop_with_a_card_apple_drives_keeps_the_apple_sentence(self):
        ids = TAHOE_AMD + " 1002:164E"
        self.assertEqual(stage("1002:164E 1002:73FF", appleids=ids), "GFX=apple")
        self.assertIn("Apple's own graphics drivers", caveat("apple", "1002:164E 1002:73FF", appleids=ids))

    def test_every_apu_id_1401_knows_is_recognised_and_nothing_else_in_its_range(self):
        out = kp.gg('for i in $(seq 4864 6655); do d=$(printf "1002:%04X" "$i"); '
                    '[ "$(amd_plugin_kind "$d")" = apu ] && echo "$d"; done', env=lg_funcs("amd_plugin_kind"))
        self.assertEqual({int(x[5:], 16) for x in out.split()}, set(amd_gpu._APUS))


class OtherFamilies(unittest.TestCase):
    """Navi 1x, Navi 3x, Vega and the GCN cards before Polaris each land on a defined path with a sentence that says what
    it gives, and no AMD id 1401 knows stages on nothing."""

    def test_navi_1x_and_vega_ids_apple_accelerates_stage_on_the_apple_path(self):
        for d in ("1002:7310", "1002:731F", "1002:7340", "1002:734F", "1002:687F", "1002:66AF", "1002:69AF",
                  "1002:66AF 8086:3E98"):
            self.assertEqual(stage(d), "GFX=apple", d)
            self.assertIn("Apple's own graphics drivers", caveat("apple", d), d)

    def test_navi_3x_stages_on_the_test_path_with_the_plain_test_sentence(self):
        for d in ("1002:744C", "1002:747E", "1002:7480"):
            self.assertEqual(stage(d), "GFX=test", d)
            self.assertIn("no card the NullMoth driver supports", caveat("test", d), d)

    def test_gcn_before_polaris_on_a_pc_stages_test_and_with_1401s_gcn_set_running_stages_apple(self):
        for d in ("1002:6798", "1002:6810", "1002:67B0", "1002:6939", "1002:7300", "1002:6658"):
            self.assertEqual(stage(d), "GFX=test", d)
            self.assertIn("no card the NullMoth driver supports", caveat("test", d), d)
            self.assertEqual(stage(d, appleids=TAHOE_AMD + " " + d), "GFX=apple", d + " accelerated by 1401's set")

    @staticmethod
    def sweep(disp):
        body = ('for d in ' + disp + '; do DISPLAYS=$d; stage_path; c=$(graphics_path_caveat); '
                'case "$GFX:$c" in apple:?*|test:?*) ;; *) echo "BAD $d $GFX";; esac; done; echo done')
        return kp.gg(body, env=f'APPLEIDS="{TAHOE_AMD}"; ' + lg_funcs("amd_apple_native", "amd_plugin_kind", "graphics_path_caveat"))

    def test_every_amd_id_1401_knows_lands_on_a_path_with_a_sentence(self):
        ids = sorted({d for lo, hi, _, _ in amd_gpu._RANGES for d in range(lo, hi + 1)} | set(amd_gpu._APUS))
        out = self.sweep(" ".join("1002:%04X" % d for d in ids))
        self.assertEqual(out.strip().splitlines()[-1:], ["done"], out[-500:])
        self.assertNotIn("BAD", out)

    def test_control_the_sweep_fires_on_an_id_with_no_path(self):
        self.assertIn("BAD 10DE:1080", self.sweep("1002:67DF 10DE:1080"))

if __name__ == "__main__":
    unittest.main()
