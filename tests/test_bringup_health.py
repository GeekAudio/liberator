"""macOS 27 bring-up scripts: a machine with no NVIDIA card, and how a start is judged healthy.

Field reports from machines without an NVIDIA card showed the window server held back for a display head that
could never come and two automatic restarts; other reports called a healthy start failed because the report job
began after the hand-over had already finished, or because the clock was set by hours during the start.
"""
import os
import shlex
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
BRINGUP = os.path.join(HERE, "..", "kit", "system", "bringup")


def bash(script, env=None):
    e = dict(os.environ)
    e.update(env or {})
    return subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, env=e, timeout=60)


def card_check(script_name, listing):
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
        f.write(listing)
    try:
        src = os.path.join(BRINGUP, script_name)
        r = bash('IOREG=/usr/sbin/ioreg; eval "$(sed -n \'/^no_nvidia_card() {/,/^}/p\' "$1")"; no_nvidia_card'
                 .replace('"$1"', '"%s"' % src), {"NO_NVIDIA_IOREG": f.name})
        return r.returncode
    finally:
        os.unlink(f.name)


INTEL_ONLY = '  "vendor-id" = <86800000>\n  "vendor-id" = <86800000>\n'
AMD_CARD = '  "vendor-id" = <86800000>\n  "vendor-id" = <02100000>\n'
NVIDIA_CARD = '  "vendor-id" = <86800000>\n  "vendor-id" = <de100000>\n'


class NoNvidiaCard(unittest.TestCase):
    def test_a_bus_without_an_nvidia_function_is_no_card(self):
        for name in ("nvload.sh", "ws-gate.sh"):
            self.assertEqual(card_check(name, INTEL_ONLY), 0, name)
            self.assertEqual(card_check(name, AMD_CARD), 0, name)

    def test_a_bus_with_an_nvidia_function_is_a_card(self):
        for name in ("nvload.sh", "ws-gate.sh"):
            self.assertEqual(card_check(name, NVIDIA_CARD), 1, name)

    def test_a_listing_that_could_not_be_read_is_not_taken_for_no_card(self):
        for name in ("nvload.sh", "ws-gate.sh"):
            self.assertEqual(card_check(name, ""), 1, name)
            self.assertEqual(card_check(name, "ioreg: error\n"), 1, name)

    def test_nvload_leaves_before_the_head_wait_and_ws_gate_before_its_own(self):
        nv = open(os.path.join(BRINGUP, "nvload.sh")).read()
        main = nv[nv.index("nvload_main() {"):]
        self.assertLess(main.index("if no_nvidia_card; then"), main.index("wait_for_head; local wr=$?"))
        self.assertIn('case "$gp" in apple|test)', main)
        ws = open(os.path.join(BRINGUP, "ws-gate.sh")).read()
        arm = ws[ws.index("arm_pipe() {"):]
        self.assertLess(arm.index("if no_nvidia_card; then"), arm.index("for i in $(seq 1 \"$WAIT_TRIES\")"))


def wait_healthy(marker, gfx=None, nvload_log="", wait_s=20, steady_s=10, ws="100", user="someone"):
    d = tempfile.mkdtemp()
    try:
        if marker is not None:
            open(os.path.join(d, "pipe"), "w").write(marker + "\n")
        if gfx is not None:
            open(os.path.join(d, "gfx"), "w").write(gfx + "\n")
        os.mkdir(os.path.join(d, "log"))
        open(os.path.join(d, "log", "nullmoth-nvload.log"), "w").write(nvload_log)
        script = ('source "%s"; nap() { echo nap >> "%s/naps"; }; ws_pid() { echo %s; }; console_user() { echo %s; }; '
                  'WAIT_S=%d; STEADY_S=%d; wait_healthy 0'
                  % (os.path.join(BRINGUP, "start-report.sh"), d, ws, user, wait_s, steady_s))
        r = bash(script, {"NM_PIPE_FINAL": os.path.join(d, "pipe"), "NM_GFXPATH": os.path.join(d, "gfx"),
                          "NM_VARLOG": os.path.join(d, "log"), "NM_REPORT_DIR": os.path.join(d, "r"),
                          "NM_REPORT_LOG": os.path.join(d, "report.log")})
        naps = 0
        if os.path.exists(os.path.join(d, "naps")):
            naps = len(open(os.path.join(d, "naps")).read().split())
        return r.returncode, r.stdout.strip(), naps
    finally:
        subprocess.run(["/bin/rm", "-rf", d])


class HealthyStart(unittest.TestCase):
    def test_a_start_nvload_already_called_healthy_is_healthy_with_no_new_log_line(self):
        self.assertEqual(wait_healthy("final 10:00:00 flip on"), (0, "0", 0))
        self.assertEqual(wait_healthy("final 10:00:00 display elsewhere"), (0, "0", 0))

    def test_a_healthy_line_written_during_the_wait_still_counts(self):
        rc, out, naps = wait_healthy(None, nvload_log="2026-01-01 10:00:00 HEALTHY: WindowServer 100 steady\n")
        self.assertEqual((rc, naps), (0, 0))

    def test_a_start_with_no_head_is_not_healthy_and_the_wait_counts_its_own_naps(self):
        rc, out, naps = wait_healthy("final 10:00:00 no head", wait_s=20)
        self.assertEqual((rc, naps), (1, 4))
        rc, out, naps = wait_healthy("final 10:00:00 display elsewhere, not steady", wait_s=10)
        self.assertEqual((rc, naps), (1, 2))

    def test_no_nvidia_card_is_healthy_once_the_window_server_is_steady_under_a_user(self):
        rc, out, naps = wait_healthy("final 10:00:00 no nvidia card", wait_s=60, steady_s=10)
        self.assertEqual((rc, out, naps), (0, "10", 2))   # the first look only records the process id

    def test_no_nvidia_card_at_the_login_window_is_not_yet_healthy(self):
        rc, out, naps = wait_healthy("final 10:00:00 no nvidia card", wait_s=20, steady_s=10, user="root")
        self.assertEqual((rc, naps), (1, 4))

    def test_the_wait_does_not_read_the_clock(self):
        s = open(os.path.join(BRINGUP, "start-report.sh")).read()
        body = s[s.index("wait_healthy() {"):s.index("\n}\n", s.index("wait_healthy() {"))]
        self.assertNotIn("now_sec", body)
        self.assertNotIn("date", body)


def start_report_fn(name, stdin="", env=None, args=()):
    src = os.path.join(BRINGUP, "start-report.sh")
    script = ('eval "$(sed -n \'/^%s() {/,/^}/p\' "%s")"; ' % (name, src)) + name
    for a in args:
        script += " " + shlex.quote(a)
    e = dict(os.environ)
    e.update(env or {})
    # the script sets A2X_REPORTS from NM_A2X_REPORTS (line 23); the extracted function only reads A2X_REPORTS
    if "NM_A2X_REPORTS" in e:
        e["A2X_REPORTS"] = e["NM_A2X_REPORTS"]
    return subprocess.run(["/bin/bash", "-c", script], input=stdin, capture_output=True, text=True, env=e, timeout=60)


def pci(cls, dev, ven, name="X"):
    """One IOPCIDevice entry as ioreg prints it: properties alphabetical, class-code first."""
    return (f"+-o {name}@0  <class IOPCIDevice, id 0x1, registered>\n  | {{\n"
            f'  |   "class-code" = <{cls}>\n  |   "device-id" = <{dev}>\n  |   "vendor-id" = <{ven}>\n  | }}\n')


class StartReportFacts(unittest.TestCase):
    """What the start report says about the PC. Both read ioreg and the engine's report folder."""

    def test_display_functions_are_listed_when_class_code_comes_before_the_ids(self):
        listing = (pci("00000300", "82250000", "de100000") + pci("00000403", "22ef0000", "de100000", "audio")
                   + pci("00000300", "c59b0000", "86800000", "igpu") + pci("00000406", "01010000", "86800000", "bridge"))
        r = start_report_fn("display_pci_list", listing)
        self.assertEqual((r.returncode, r.stdout.strip()), (0, "10DE:2582 8086:9BC5"), r.stderr)

    def test_one_machine_has_one_name_across_its_reports(self):
        """Counting machines by processor name plus card plus memory split single machines in two: OpenCore can set the
        processor name, 24 of 101 Beta 10/11 reports read "Apple M2 Ultra", and the count of machines that never
        reached a desktop came out half again too high (32 instead of 20, 9 with a supported card instead of 3)."""
        src = open(os.path.join(BRINGUP, "start-report.sh"), encoding="utf-8").read()
        self.assertIn("IOPlatformUUID", src)
        self.assertIn('"machine": "%s"', src)
        self.assertIn("shasum -a 256", src)          # the id names nobody: only a digest of it is sent
        self.assertIn("cut -c1-16", src)

    def test_the_report_says_why_the_window_server_went_ahead_on_the_firmware_screen(self):
        src = os.path.join(BRINGUP, "start-report.sh")
        with tempfile.TemporaryDirectory() as d:
            open(os.path.join(d, "nullmoth-ws-gate.log"), "w").write(
                "2026-12-01 10:00:00 old start - starting WindowServer on it\n"
                "2026-12-01 10:05:00 == first WindowServer start this boot: waiting for the AMD/Intel driver's framebuffer (up to 300 s)\n"
                "2026-12-01 10:05:24 no AMD/Intel framebuffer after ~24 s and none can come: the AMD/Intel driver attached without a "
                "display (its last display line: no framebuffer (102)) - starting WindowServer on the firmware's framebuffer\n")
            script = ("eval \"$(sed -n '/^lines_since() {/,/^}/p;/^start_facts() {/,/^}/p' %s)\"; VARLOG=%s; start_facts 0 1 0; "
                      "printf '%%s\\n' \"$F_GATE\"" % (shlex.quote(src), shlex.quote(d)))
            r = subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.stdout.strip(), "no AMD/Intel framebuffer after ~24 s and none can come: the AMD/Intel driver attached "
                             "without a display (its last display line: no framebuffer (102)) - starting WindowServer on the firmware's "
                             "framebuffer", r.stderr)
        text = open(src, encoding="utf-8").read()
        self.assertIn('echo "window server gate: ${F_GATE:-not logged}"', text)
        self.assertIn('"window_server_gate": "%s"', text)

    def test_the_graphics_path_is_the_one_the_package_wrote(self):
        with tempfile.TemporaryDirectory() as d:
            f = os.path.join(d, "graphics-path")
            open(f, "w").write("test\n")
            r = start_report_fn("graphics_path_now", env={"GFXPATH": f})
            self.assertEqual(r.stdout.strip(), "test", r.stderr)

    def test_with_no_path_file_the_loaded_driver_names_the_path(self):
        env = {"GFXPATH": "/nonexistent/graphics-path"}
        self.assertEqual(start_report_fn("graphics_path_now", env=env, args=["com.nullmoth.NVAccel com.nullmoth.NVRM"]).stdout.strip(), "nvidia")
        self.assertEqual(start_report_fn("graphics_path_now", env=env, args=["com.nullmoth.NMXGPU"]).stdout.strip(), "test")

    def test_a_pc_on_no_known_path_is_not_reported_as_an_nvidia_one(self):
        # POSITIVE CONTROL for the field data: this used to answer "nvidia", so 16 failed reports from PCs with no
        # NVIDIA card read as NVIDIA machines and the paths could not be told apart
        r = start_report_fn("graphics_path_now", env={"GFXPATH": "/nonexistent/graphics-path"}, args=["com.nullmoth.NMXAudio"])
        self.assertEqual(r.stdout.strip(), "unknown")

    def test_a_display_function_with_the_ids_before_the_class_code_is_listed_too(self):
        listing = ('+-o X@0  <class IOPCIDevice, id 0x1>\n  |   "vendor-id" = <02100000>\n  |   "device-id" = <4f740000>\n'
                   '  |   "class-code" = <00000300>\n')
        self.assertEqual(start_report_fn("display_pci_list", listing).stdout.strip(), "1002:744F")

    def test_negative_non_display_functions_and_an_empty_listing_give_nothing(self):
        self.assertEqual(start_report_fn("display_pci_list", pci("00000403", "22ef0000", "de100000")).stdout.strip(), "")
        self.assertEqual(start_report_fn("display_pci_list", "").stdout.strip(), "")

    def stops_dir(self):
        d = tempfile.mkdtemp(prefix="a2x-reports-")
        files = [("a.log", ""), ("b.log", "x\na2x-stop: program Foo\n"), ("c.log", "[host] SIG11 at 0x0\n"),
                 ("d.log", "ran fine\n"), ("e.txt", "a2x-stop: not a .log file\n")]
        for i, (n, body) in enumerate(files):
            with open(os.path.join(d, n), "w") as fh:
                fh.write(body)
            os.utime(os.path.join(d, n), (1000 + i, 1000 + i))
        return d

    def test_the_script_takes_the_report_folder_from_nm_a2x_reports(self):
        with open(os.path.join(BRINGUP, "start-report.sh")) as fh:
            self.assertIn("A2X_REPORTS=${NM_A2X_REPORTS:-/private/var/tmp/a2x-reports}", fh.read())

    def test_only_engine_logs_that_hold_a_stop_are_counted_newest_first(self):
        d = self.stops_dir()
        try:
            r = start_report_fn("engine_stop_files", env={"NM_A2X_REPORTS": d})
            self.assertEqual(r.stdout.split(), ["c.log", "b.log"], r.stderr)    # 5 files, 2 stops
        finally:
            subprocess.run(["/bin/rm", "-rf", d])

    def test_negative_a_folder_of_empty_logs_or_no_folder_counts_zero(self):
        d = tempfile.mkdtemp(prefix="a2x-reports-")
        try:
            for n in ("a.log", "b.log", "c.log"):
                open(os.path.join(d, n), "w").close()
            self.assertEqual(start_report_fn("engine_stop_files", env={"NM_A2X_REPORTS": d}).stdout, "")
        finally:
            subprocess.run(["/bin/rm", "-rf", d])
        self.assertEqual(start_report_fn("engine_stop_files", env={"NM_A2X_REPORTS": d + "-missing"}).stdout, "")

    def test_the_report_counts_and_lists_stops_through_that_one_function(self):
        s = open(os.path.join(BRINGUP, "start-report.sh")).read()
        self.assertIn("P_STOPS=$(engine_stop_files | grep -c .)", s)
        self.assertIn("engine_stop_files | head -n 6", s)
        self.assertNotIn("ls /private/var/tmp/a2x-reports", s)


PCIMSG = ("controller IOPCIMessagedInterruptController sources 0x70+400, destination the MADT's local APIC 0x0 "
          "(MADT entry 0x0, own 0x0)")
PCIMSG_LISTING = ("+-o A2XACPIPlatformExpert  <class A2XACPIPlatformExpert, id 0x100000110, registered>\n    {\n"
                  '      "IOClass" = "A2XACPIPlatformExpert"\n      "pci-messages" = "%s"\n    }\n' % PCIMSG)
NO_PCIMSG_LISTING = ("+-o A2XACPIPlatformExpert  <class A2XACPIPlatformExpert, id 0x100000110, registered>\n    {\n"
                     '      "IOClass" = "A2XACPIPlatformExpert"\n    }\n')
NVINTR = "source 1 (messaged), 212 taken and 212 claimed during the adapter start"
NVINTR_LISTING = ('+-o NVRM  <class NVRM, id 0x100000420, registered>\n    {\n      "IOClass" = "NVRM"\n'
                  '      "nvrm-interrupts" = "%s"\n    }\n' % NVINTR)


class StartReportNvidiaInterrupts(unittest.TestCase):
    """NVRM's interrupt sentence for the start is printed before the system log starts; the report reads it from the
    registry key, and a machine with no NVRM or an older one still gets its report."""

    def report(self, listing):
        src = os.path.join(BRINGUP, "start-report.sh")
        d = tempfile.mkdtemp(prefix="nvintr-")
        lst = os.path.join(d, "listing")
        with open(lst, "w") as fh:
            fh.write(listing)
        fns = "".join('eval "$(sed -n \'/^%s() {/,/^}/p\' %s)"; ' % (f, shlex.quote(src))
                      for f in ("nvrm_interrupts", "redact", "json_str", "write_text", "write_json"))
        line = [l.strip() for l in open(src) if l.strip().startswith("P_NVINTR=")]
        self.assertEqual(len(line), 1, line)
        script = (fns + 'ioreg_out() { case "$*" in *"-rc NVRM "*) cat "$LST";; esac; }; ' + line[0] + "; "
                  'write_text "$D/r.txt" headline 5 && write_json "$D/r.json" first-desktop 5')
        r = bash(script, {"LST": lst, "D": d})
        import json
        text = open(os.path.join(d, "r.txt")).read() if os.path.exists(os.path.join(d, "r.txt")) else ""
        js = json.load(open(os.path.join(d, "r.json"))) if os.path.exists(os.path.join(d, "r.json")) else {}
        return r.returncode, text, js

    def test_the_sentence_on_the_driver_entry_is_in_both_reports(self):
        rc, text, js = self.report(NVINTR_LISTING)
        self.assertEqual(rc, 0)
        self.assertIn("NVIDIA interrupts: " + NVINTR + "\n", text)
        self.assertEqual(js.get("nvidia_interrupts"), NVINTR)

    def test_negative_no_key_or_no_driver_says_not_published_and_the_report_still_succeeds(self):
        for name, listing in (("no key", NVINTR_LISTING.replace("nvrm-interrupts", "nvrm-other")), ("no driver", "")):
            rc, text, js = self.report(listing)
            self.assertEqual(rc, 0, name)
            self.assertIn("NVIDIA interrupts: not published (no NVRM, or one older than the key)\n", text, name)
            self.assertTrue(js.get("nvidia_interrupts", "").startswith("not published"), name)
            self.assertNotIn("taken and", text, name)


class StartReportPciMessages(unittest.TestCase):
    """The platform kext's PCI message sentence is printed before the system log starts; the report reads it from
    the registry key, and a machine without the key (older kext, no platform kext) still gets its report."""

    def report(self, listing):
        """pc_facts' own ioreg line through a stand-in ioreg, then the text and JSON reports; returns (rc, text, json)."""
        src = os.path.join(BRINGUP, "start-report.sh")
        d = tempfile.mkdtemp(prefix="pcimsg-")
        lst = os.path.join(d, "listing")
        with open(lst, "w") as fh:
            fh.write(listing)
        fns = "".join('eval "$(sed -n \'/^%s() {/,/^}/p\' %s)"; ' % (f, shlex.quote(src))
                      for f in ("pci_messages", "redact", "json_str", "write_text", "write_json"))
        line = [l.strip() for l in open(src) if l.strip().startswith("P_PCIMSG=")]
        self.assertEqual(len(line), 1, line)
        script = (fns + 'ioreg_out() { case "$*" in *A2XACPIPlatformExpert*) cat "$LST";; esac; }; ' + line[0] + "; "
                  'write_text "$D/r.txt" headline 5 && write_json "$D/r.json" first-desktop 5')
        r = bash(script, {"LST": lst, "D": d})
        import json
        text = open(os.path.join(d, "r.txt")).read() if os.path.exists(os.path.join(d, "r.txt")) else ""
        js = json.load(open(os.path.join(d, "r.json"))) if os.path.exists(os.path.join(d, "r.json")) else {}
        return r.returncode, text, js

    def test_the_sentence_on_the_registry_entry_is_in_both_reports(self):
        rc, text, js = self.report(PCIMSG_LISTING)
        self.assertEqual(rc, 0)
        self.assertIn("PCI messages: " + PCIMSG + "\n", text)
        self.assertEqual(js.get("pci_messages"), PCIMSG)

    def test_negative_no_key_or_no_class_says_not_published_and_the_report_still_succeeds(self):
        for name, listing in (("no key", NO_PCIMSG_LISTING), ("no class", "")):
            rc, text, js = self.report(listing)
            self.assertEqual(rc, 0, name)
            self.assertIn("PCI messages: not published (no platform kext, or one older than the key)\n", text, name)
            self.assertTrue(js.get("pci_messages", "").startswith("not published"), name)
            self.assertNotIn("controller", text, name)

    def test_the_sentence_is_read_from_the_platform_class_by_registry_key(self):
        r = start_report_fn("pci_messages", PCIMSG_LISTING + PCIMSG_LISTING.replace("0x70", "0x99"))
        self.assertEqual((r.returncode, r.stdout), (0, PCIMSG + "\n"), "first entry only, one line")
        s = open(os.path.join(BRINGUP, "start-report.sh")).read()
        self.assertIn("ioreg_out -rc A2XACPIPlatformExpert -d1 -w0 | pci_messages", s)


GFX_LISTING = ("Index Refs Address            Size       Wired      Name (Version) UUID <Linked Against>\n"
               "  120    3 0xffffff7f81200000 0x2b000    0x2b000    com.apple.iokit.IOGraphicsFamily (598) "
               "11111111-2222-3333-4444-555555555555 <5 4 3>\n"
               "  140    0 0xffffff7f82000000 0x400000   0x400000   com.apple.kext.AMDRadeonX4000 (5.0.4) "
               "11111111-2222-3333-4444-555555555556 <120 5>\n"
               "  141    0 0xffffff7f83000000 0x10000    0x10000    com.nullmoth.NMXGPU (1.0) "
               "11111111-2222-3333-4444-555555555557 <120>\n"
               "    2   90 0xffffff8000000000 0x0        0x0        com.apple.kpi.bsd (25.0.0) "
               "11111111-2222-3333-4444-555555555558\n")


class StartReportGraphicsDrivers(unittest.TestCase):
    """The report names the loaded graphics drivers of every vendor, so a machine with no desktop shows whether
    Apple's carried AMD or Intel drivers loaded at all; an empty listing still gives a report."""

    def report(self, gfx):
        """pc_facts' parse of a kext listing, then write_text and write_json; returns (rc, text, json)."""
        src = os.path.join(BRINGUP, "start-report.sh")
        d = tempfile.mkdtemp(prefix="gfxkexts-")
        fns = "".join('eval "$(sed -n \'/^%s() {/,/^}/p\' %s)"; ' % (f, shlex.quote(src))
                      for f in ("graphics_kexts", "redact", "json_str", "write_text", "write_json"))
        r = bash(fns + 'P_GFX=$(printf "%s" "$LST" | graphics_kexts); '
                 'write_text "$D/r.txt" headline 5 && write_json "$D/r.json" first-desktop 5', {"LST": gfx, "D": d})
        import json
        text = open(os.path.join(d, "r.txt")).read() if os.path.exists(os.path.join(d, "r.txt")) else ""
        js = json.load(open(os.path.join(d, "r.json"))) if os.path.exists(os.path.join(d, "r.json")) else {}
        return r.returncode, text, js

    def test_apple_amd_and_graphics_family_drivers_are_listed_with_versions_in_both_reports(self):
        want = "com.apple.iokit.IOGraphicsFamily (598), com.apple.kext.AMDRadeonX4000 (5.0.4)"
        rc, text, js = self.report(GFX_LISTING)
        self.assertEqual(rc, 0)
        self.assertIn("graphics drivers loaded: " + want + "\n", text)
        self.assertEqual(js.get("graphics_drivers_loaded"), want)
        self.assertNotIn("kpi.bsd", text, "a non-graphics kext is not listed")
        self.assertNotIn("NMXGPU (", text, "NullMoth's own stay in their own field")

    def test_the_arc_and_rx_9000_packages_kernel_drivers_are_listed(self):
        row = ("  150    0 0xffffff7f84000000 0x10000    0x10000    %s (1.0) 11111111-2222-3333-4444-55555555555%d <120>\n")
        lst = "".join(row % (k, i) for i, k in enumerate(("com.arcxe.driver.ArcXe", "com.arcxe.driver.ArcXeFB",
                                                           "com.hackintosh.RDNA4FB", "com.navi48.accelprobe")))
        rc, text, js = self.report(lst)
        self.assertEqual(js.get("graphics_drivers_loaded"), "com.arcxe.driver.ArcXe (1.0), com.arcxe.driver.ArcXeFB (1.0), "
                         "com.hackintosh.RDNA4FB (1.0), com.navi48.accelprobe (1.0)", text)

    def test_negative_an_empty_listing_says_none_loaded_and_the_json_still_parses(self):
        for name, listing in (("empty", ""), ("no graphics", GFX_LISTING.splitlines(True)[-1])):
            rc, text, js = self.report(listing)
            self.assertEqual(rc, 0, name)
            self.assertIn("graphics drivers loaded: none loaded\n", text, name)
            self.assertEqual(js.get("graphics_drivers_loaded"), "none loaded", name)
            self.assertIn("healthy", js, name)

    def test_the_field_reads_the_same_listing_as_the_nullmoth_drivers(self):
        s = open(os.path.join(BRINGUP, "start-report.sh")).read()
        self.assertIn('P_GFX=$(printf \'%s\\n\' "$kl" | graphics_kexts)', s)
        self.assertIn('P_KEXTS=$(printf \'%s\\n\' "$kl" | grep -o', s)


# --- nvload: the automatic restart at 150 s without a head is made only when it can help ---
NVLOAD_STUBS = r"""
set -u
. "$SRC"
sleep() { :; }
heads() { echo 0; }
display_elsewhere() { echo "no (stand-in)"; return 1; }
autogo_state() { echo "$AUTOGO"; }
kmutil() { local i=0; while [ $i -lt "$LOADED" ]; do echo "  $((i + 100)) 0 0xffffff 0x1 0x1 com.nullmoth.Ext$i"; i=$((i + 1)); done; }
head_diag() { :; }
run_bounded() { shift; "$@"; }
nvram() { :; }
NVGO=/usr/bin/true; GO2_SETTLE_TRIES=1
console_user() { :; }
restart_machine() { echo "RESTARTING"; }
RESTARTS="$TMPD/restarts"
HEAD_RESTART_TRY=3; HEAD_WAIT_TRIES=4; HEAD_DIAG_TRY=999
wait_for_head; echo "rc=$?"
"""


def nvload_wait(loaded, autogo):
    with tempfile.TemporaryDirectory() as d:
        # the stand-in kmutil names the four real extensions, so the script's own count is what is tested
        stubs = NVLOAD_STUBS.replace("com.nullmoth.Ext$i", "com.nullmoth.$(echo NVRM NVAccel NVRMFB NVRMAGDC | cut -d' ' -f$((i + 1)))")
        r = bash(stubs, {"SRC": os.path.join(BRINGUP, "nvload.sh"), "AUTOGO": autogo, "LOADED": str(loaded), "TMPD": d})
        return r.stdout + r.stderr


class NvloadRestartOnlyWhenItHelps(unittest.TestCase):
    def test_with_driver_extensions_missing_no_restart_is_made_and_the_count_is_said(self):
        out = nvload_wait(2, "go(2) failed")
        self.assertIn("2 of 4 driver extensions loaded: a restart would not help", out)
        self.assertNotIn("RESTARTING", out)
        self.assertIn("STOP: NVAccel published no head within 8 s - the screen stays on the software compositor", out)

    def test_with_no_driver_extension_loaded_no_restart_is_made(self):
        out = nvload_wait(0, "")
        self.assertIn("0 of 4 driver extensions loaded: a restart would not help", out)
        self.assertNotIn("RESTARTING", out)

    def test_with_every_extension_loaded_and_autogo_not_failed_no_restart_is_made(self):
        out = nvload_wait(4, "scheduled +100 s")
        self.assertIn("no automatic restart: auto-go 'scheduled +100 s' has not failed after its retry", out)
        self.assertNotIn("RESTARTING", out)

    def test_control_every_extension_loaded_and_go2_failed_after_its_retry_still_restarts(self):
        out = nvload_wait(4, "go(2) failed")
        self.assertIn("go(2) retry did NOT recover", out)
        self.assertIn("no display head this start: restarting the machine (automatic restart 1 of 2)", out)
        self.assertIn("RESTARTING", out)


# --- ws-gate: a wait that cannot end in what it waits for is left once IOKit is quiet ---
WSGATE_STUBS = r"""
set -u
. "$SRC"
LOG="$TMPD/ws.log"; MARK="$TMPD/mark"; ELSEWHERE_MARK="$TMPD/elsewhere"; LEGACY_MARK="$TMPD/legacy"; WAIT_TRIES=10
sleep() { :; }
coredisplay_off() { echo off > "$TMPD/iop"; }
polls() { local n; n=$(cat "$TMPD/n" 2>/dev/null || echo 0); echo $((n + 1)) > "$TMPD/n"; echo $((n + 1)); }
fake_ioreg() {
  case "$*" in
    *"-p IOService"*) echo "+-o Root  <class IORegistryEntry, id 0x1, retain 9>"
                      echo "  +-o PC  <class IOPlatformExpertDevice, id 0x2, registered, matched, active, busy $BUSY (10 ms), retain 9>";;
    *IOAccelerator*) [ "$(polls)" -ge "$ACCEL_AT" ] && echo "+-o IntelAccelerator  <class IntelAccelerator, id 0x3>";;
    *NVRM*) [ "$NVRM" = 1 ] && echo "+-o NVRM  <class NVRM, id 0x4>";;
    *"-c NMXGPU "*) local k=0; while [ "$k" -lt "${NMX:-0}" ]; do echo "+-o NMXGPU  <class NMXGPU, id 0x5$k>"; k=$((k + 1)); done;;
    *"-c NMXGPUFB "*) [ "${FB:-0}" = 1 ] && echo "+-o NMXGPUIntelFB  <class NMXGPUIntelFB, id 0x6>";;
  esac
  return 0
}
IOREG=fake_ioreg
kmsg() { [ -z "${KMSG:-}" ] || printf '%b\n' "$KMSG"; }
kmutil_loaded() {
  echo "Index Refs Address            Size       Wired      Name (Version) UUID <Linked Against>"
  case "$*" in *"--collection aux"*) [ "$AUX" = 1 ] && echo "  201    0 0xffffff 0x1 0x1 com.nullmoth.NMXAudio (1.0) X <1>";;
    *) [ "$WEB" = 1 ] && echo "  202    0 0xffffff 0x1 0x1 com.nvidia.web.NVDAResmanWeb (1) X <1>";; esac
}
sysctl_r() { case "$1" in debug.nvaccel_heads_published) echo 0;; esac; }
display_elsewhere() { echo "no (stand-in)"; return 1; }
no_nvidia_card() { return 1; }
graphics_path() { echo "$GP"; }
place_cryptexes() { :; }
start_windowserver() { echo "STARTED"; }
"""


def wsgate(call, gp="apple", busy=0, aux=1, nvrm=0, web=0, accel_at=999, nmx=0, kmsg="", fb=0):
    with tempfile.TemporaryDirectory() as d:
        r = bash(WSGATE_STUBS + call + "\n", {"SRC": os.path.join(BRINGUP, "ws-gate.sh"), "TMPD": d, "GP": gp, "BUSY": str(busy),
                                              "AUX": str(aux), "NVRM": str(nvrm), "WEB": str(web), "ACCEL_AT": str(accel_at),
                                              "NMX": str(nmx), "KMSG": kmsg, "FB": str(fb)})
        log = open(os.path.join(d, "ws.log")).read() if os.path.exists(os.path.join(d, "ws.log")) else ""
        mark = open(os.path.join(d, "mark")).read() if os.path.exists(os.path.join(d, "mark")) else ""
        return r.stdout + r.stderr, log, mark


def undated(text):
    return [ln.split(" ", 2)[2] if ln[:2] == "20" else ln for ln in text.splitlines()]


def unclocked(mark):
    return [" ".join(w for w in ln.split() if ":" not in w) for ln in mark.splitlines()]


class WsGateLeavesAWaitThatCannotEnd(unittest.TestCase):
    def test_apple_path_quiet_with_the_aux_collection_loaded_and_no_accelerator_leaves_after_three_answers(self):
        _, log, mark = wsgate("await_apple_accel")
        self.assertIn("no accelerator after ~6 s and none can come: IOKit is quiet with the auxiliary collection loaded", log)
        self.assertNotIn("timed out", log)
        self.assertEqual(unclocked(mark), ["software no-apple-accelerator"])

    def test_control_apple_path_while_iokit_is_busy_the_wait_runs_its_full_time(self):
        _, log, _ = wsgate("await_apple_accel", busy=1)
        self.assertIn("timed out: no accelerator after 20 s - starting WindowServer without it", log)
        self.assertNotIn("none can come", log)

    def test_control_apple_path_quiet_before_the_aux_collection_loads_the_wait_runs_its_full_time(self):
        _, log, _ = wsgate("await_apple_accel", aux=0)
        self.assertIn("timed out: no accelerator after 20 s", log)
        self.assertNotIn("none can come", log)

    def test_control_apple_path_an_accelerator_that_comes_late_while_busy_is_still_waited_for(self):
        _, log, mark = wsgate("await_apple_accel", busy=1, accel_at=8)
        self.assertIn("accelerator after ~16 s - starting WindowServer on it", log)
        self.assertEqual(unclocked(mark), ["apple"])

    def test_control_apple_path_healthy_start_logs_the_same_two_lines_as_before(self):
        _, log, _ = wsgate("await_apple_accel", accel_at=1)
        self.assertEqual(undated(log), ["== first WindowServer start this boot: waiting for Apple's graphics accelerator (up to 20 s)",
                                        "accelerator after ~2 s - starting WindowServer on it"])

    def test_apple_path_the_window_server_starts_after_an_early_leave_exactly_as_after_a_timeout(self):
        out_early, _, mark_early = wsgate("wsgate_main")
        out_late, _, mark_late = wsgate("wsgate_main", busy=1)
        self.assertIn("STARTED", out_early)
        self.assertIn("STARTED", out_late)
        self.assertEqual(unclocked(mark_early), unclocked(mark_late))

    def test_nvidia_path_a_card_the_driver_did_not_take_is_left_after_three_answers(self):
        _, log, mark = wsgate("arm_pipe", gp="nvidia")
        self.assertIn("no NVAccel head after ~6 s and none can come: IOKit is quiet with the auxiliary collection loaded, "
                      "and the NVIDIA driver did not take this card (no NVRM service)", log)
        self.assertNotIn("timed out", log)
        self.assertNotIn("armed", mark)

    def test_control_nvidia_path_a_card_nvrm_took_is_waited_for_the_full_time(self):
        _, log, _ = wsgate("arm_pipe", gp="nvidia", nvrm=1)
        self.assertIn("timed out: no NVAccel head after 20 s - starting WindowServer on the software compositor", log)
        self.assertNotIn("none can come", log)

    def test_nvidia_path_a_card_held_by_nvidias_own_legacy_driver_is_left_after_three_answers(self):
        _, log, mark = wsgate("arm_pipe", gp="nvidia", web=1)
        self.assertIn("no NVAccel head after ~6 s and none can come: IOKit is quiet with the auxiliary collection loaded, "
                      "and NVIDIA's own legacy driver holds this card (no NVRM service, so no NVAccel head) - starting "
                      "WindowServer on NVIDIA's own legacy driver", log)
        self.assertNotIn("timed out", log)
        self.assertNotIn("software compositor", log)
        self.assertEqual(unclocked(mark), ["legacy"])

    def test_control_nvidia_path_legacy_driver_loaded_but_nvrm_took_the_card_is_waited_for_the_full_time(self):
        _, log, _ = wsgate("arm_pipe", gp="nvidia", web=1, nvrm=1)
        self.assertIn("timed out: no NVAccel head after 20 s - starting WindowServer on the software compositor", log)
        self.assertNotIn("none can come", log)

    def test_control_nvidia_path_legacy_driver_while_iokit_is_busy_or_before_aux_the_wait_runs_its_full_time(self):
        for kw in ({"busy": 1}, {"aux": 0}):
            _, log, mark = wsgate("arm_pipe", gp="nvidia", web=1, **kw)
            self.assertIn("timed out: no NVAccel head after 20 s", log)
            self.assertNotIn("legacy", mark)

    def test_nvidia_path_legacy_start_skips_the_metal_pipe_checks_and_turns_the_display_preference_off(self):
        with tempfile.TemporaryDirectory() as d:
            r = bash(WSGATE_STUBS + "wsgate_main\n", {"SRC": os.path.join(BRINGUP, "ws-gate.sh"), "TMPD": d, "GP": "nvidia",
                                                     "BUSY": "0", "AUX": "1", "NVRM": "0", "WEB": "1", "ACCEL_AT": "999"})
            log = open(os.path.join(d, "ws.log")).read()
            self.assertIn("STARTED", r.stdout)
            self.assertIn("card held by NVIDIA's own legacy driver: no Metal display pipe this start", log)
            self.assertNotIn("framebuffer link", log)
            self.assertNotIn("REFUSING", log)
            self.assertEqual(open(os.path.join(d, "iop")).read().strip(), "off")
            self.assertTrue(os.path.exists(os.path.join(d, "legacy")))

    def test_control_nvidia_path_while_iokit_is_busy_the_wait_runs_its_full_time(self):
        _, log, _ = wsgate("arm_pipe", gp="nvidia", busy=2)
        self.assertIn("timed out: no NVAccel head after 20 s", log)

    def test_nvidia_path_the_window_server_starts_after_an_early_leave_exactly_as_after_a_timeout(self):
        out_early, log_early, mark_early = wsgate("wsgate_main", gp="nvidia")
        out_late, log_late, mark_late = wsgate("wsgate_main", gp="nvidia", nvrm=1)
        self.assertIn("none can come", log_early)
        self.assertIn("STARTED", out_early)
        self.assertIn("STARTED", out_late)
        self.assertEqual(unclocked(mark_early), unclocked(mark_late))
        self.assertEqual(undated(log_early)[2:], undated(log_late)[2:])

    def test_test_path_with_no_amd_intel_driver_service_is_left_after_three_answers(self):
        # a machine whose only graphics is an NVIDIA card older than Kepler: the test drivers take no chip
        _, log, mark = wsgate("await_nmx_fb", gp="test")
        self.assertIn("no AMD/Intel framebuffer after ~6 s and none can come: IOKit is quiet with the auxiliary collection "
                      "loaded and the AMD/Intel driver took no chip - starting WindowServer on the firmware's framebuffer", log)
        self.assertEqual(unclocked(mark), ["firmware no-nmx-gpu"])

    # The AMD/Intel driver attached (or failed to) on its own thread and printed its verdict; no framebuffer came.
    NOFB = r"NullMoth display: the scan-out buffer would not map (102)\nNullMoth display: no framebuffer (102)\nNullMoth GPU: driving 8086:1616"

    def test_test_path_driver_attached_without_a_framebuffer_is_left_after_two_answers_and_says_why(self):
        _, log, mark = wsgate("await_nmx_fb", gp="test", nmx=1, busy=1, kmsg=self.NOFB)
        self.assertIn("no AMD/Intel framebuffer after ~4 s and none can come: the AMD/Intel driver attached without a display "
                      "(its last display line: no framebuffer (102)) - starting WindowServer on the firmware's framebuffer", log)
        self.assertNotIn("timed out", log)
        self.assertEqual(unclocked(mark), ["firmware nmx-attached-no-framebuffer"])

    def test_test_path_driver_whose_attach_failed_is_left_after_two_answers(self):
        _, log, mark = wsgate("await_nmx_fb", gp="test", nmx=1, busy=1, kmsg=r"NullMoth GPU: no driver took 8086:0116")
        self.assertIn("none can come: the AMD/Intel driver's attach failed (no driver took the chip)", log)
        self.assertEqual(unclocked(mark), ["firmware nmx-attach-failed"])

    def test_control_test_path_two_chips_and_one_verdict_still_waits_the_full_time(self):
        _, log, mark = wsgate("await_nmx_fb", gp="test", nmx=2, busy=1, kmsg=self.NOFB)
        self.assertIn("timed out: no AMD/Intel framebuffer after 20 s", log)
        self.assertEqual(unclocked(mark), ["firmware no-nmx-framebuffer"])

    def test_control_test_path_a_published_framebuffer_still_wins_over_the_verdict(self):
        _, log, mark = wsgate("await_nmx_fb", gp="test", nmx=1, fb=1, kmsg=r"NullMoth GPU: driving 8086:1616")
        self.assertIn("framebuffer after ~2 s - starting WindowServer on it", log)
        self.assertEqual(unclocked(mark), ["nmx"])

    def test_control_test_path_waits_the_full_time_while_busy_before_aux_or_with_the_driver_on_a_chip(self):
        for kw in ({"busy": 1}, {"aux": 0}, {"nmx": 1}):
            _, log, mark = wsgate("await_nmx_fb", gp="test", **kw)
            self.assertIn("timed out: no AMD/Intel framebuffer after 20 s", log, kw)
            self.assertEqual(unclocked(mark), ["firmware no-nmx-framebuffer"], kw)


# --- nvload on the Maxwell/Pascal route: NVIDIA's own driver holds the card, judged by the window server alone ---
NVLOAD_MAIN_STUBS = r"""
set -u
. "$SRC"
LOG="$TMPD/nvload.log"; PIPE_DONE="$TMPD/pipe"; RESTARTS="$TMPD/restarts"
HEAD_WAIT_TRIES=8; HEAD_RESTART_TRY=999; HEAD_DIAG_TRY=999
sleep() { :; }
heads() { echo 0; }
display_elsewhere() { echo "no (stand-in)"; return 1; }
no_nvidia_card() { return 1; }
autogo_state() { :; }
go2_retry() { return 1; }
ioreg() { case "$*" in *"-c NVRM"*) [ "$NVRM" = 1 ] && echo "+-o NVRM  <class NVRM, id 0x4>";; esac; return 0; }
kmutil() { [ "$WEB" = 1 ] && echo "  202    0 0xffffff 0x1 0x1 com.nullmoth.NVRMLegacy (1.0.0) X <1>"; return 0; }
pgrep() { if [ "$WS_STEADY" = 1 ]; then echo 100; else n=$(cat "$TMPD/ws" 2>/dev/null || echo 0); echo $((n + 1)) > "$TMPD/ws"; echo $((n + 200)); fi; }
arm_display() { echo "ARMED"; }
( nvload_main ); echo "rc=$?"
"""


def nvload_main(nvrm=0, web=1, ws_steady=1):
    with tempfile.TemporaryDirectory() as d:
        r = bash(NVLOAD_MAIN_STUBS, {"SRC": os.path.join(BRINGUP, "nvload.sh"), "TMPD": d, "NVRM": str(nvrm), "WEB": str(web),
                                     "WS_STEADY": str(ws_steady)})
        log = open(os.path.join(d, "nvload.log")).read() if os.path.exists(os.path.join(d, "nvload.log")) else ""
        pipe = open(os.path.join(d, "pipe")).read() if os.path.exists(os.path.join(d, "pipe")) else ""
        return r.stdout + r.stderr, log, " ".join(pipe.split()[2:])


class NvloadLegacyDriverHoldsTheCard(unittest.TestCase):
    def test_legacy_card_with_a_steady_window_server_is_healthy_and_says_the_display_is_on_nvidias_own_driver(self):
        out, log, final = nvload_main()
        self.assertIn("no NVAccel head after ~6 s: NVIDIA's own legacy driver holds the card (no NVRM service)", log)
        self.assertIn("HEALTHY: the display is on NVIDIA's own legacy driver (WindowServer 100 steady 2 min); "
                      "NullMoth's display pipe is not used", log)
        self.assertEqual(final, "legacy driver")
        self.assertNotIn("STOP", log)
        self.assertNotIn("unbound", out)

    def test_negative_legacy_card_with_a_window_server_that_does_not_stay_up_is_not_healthy(self):
        out, log, final = nvload_main(ws_steady=0)
        self.assertNotIn("HEALTHY", log)
        self.assertIn("the window server did not stay up on NVIDIA's own legacy driver in 5 min", log)
        self.assertEqual(final, "legacy driver, not steady")
        self.assertNotIn("unbound", out)

    def test_control_standard_card_nvrm_took_still_waits_for_its_head_and_ends_no_head(self):
        for web in (0, 1):
            out, log, final = nvload_main(nvrm=1, web=web)
            self.assertIn("STOP: NVAccel published no head within 16 s", log)
            self.assertNotIn("legacy", log)
            self.assertEqual(final, "no head")

    def test_the_report_counts_a_legacy_driver_start_healthy_and_a_not_steady_one_not(self):
        self.assertEqual(wait_healthy("final 10:00:00 legacy driver"), (0, "0", 0))
        rc, _, naps = wait_healthy("final 10:00:00 legacy driver, not steady", wait_s=10)
        self.assertEqual((rc, naps), (1, 2))


if __name__ == "__main__":
    unittest.main()

