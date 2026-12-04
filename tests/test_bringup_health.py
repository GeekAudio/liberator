"""macOS 27 bring-up scripts: a machine with no NVIDIA card, and how a start is judged healthy.

Field reports from machines without an NVIDIA card showed the window server held back for a display head that
could never come and two automatic restarts; other reports called a healthy start failed because the report job
began after the hand-over had already finished, or because the clock was set by hours during the start.
"""
import os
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


def start_report_fn(name, stdin="", env=None):
    src = os.path.join(BRINGUP, "start-report.sh")
    script = ('eval "$(sed -n \'/^%s() {/,/^}/p\' "%s")"; ' % (name, src)) + name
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


if __name__ == "__main__":
    unittest.main()

