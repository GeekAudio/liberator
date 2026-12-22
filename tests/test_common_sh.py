"""kit/lib/common.sh: the shared installer helpers, the copies inside the installers, and the loops that were unbounded."""
import hashlib
import http.server
import os
import re
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIB = (ROOT / "kit/lib/common.sh").read_text()


def block(name):
    return re.search(r"^# >>> common\.sh " + name + r"\n.*?^# <<< common\.sh " + name + r"\n", LIB, re.S | re.M).group(0)


def bash(script, timeout=20, env=None):
    return subprocess.run(["/bin/bash", "-c", script], capture_output=True, text=True, timeout=timeout, env=env)


class Serve:
    """A local HTTP server: /good, /slow (sleeps 5 s)."""
    def __enter__(self):
        outer = self

        class H(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                if self.path == "/slow":
                    time.sleep(5)
                body = b"firmware bytes\n"
                self.send_response(200); self.send_header("Content-Length", str(len(body))); self.end_headers()
                try:
                    self.wfile.write(body)
                except OSError:
                    pass

            def log_message(self, *a):
                pass
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        self.url = "http://127.0.0.1:%d" % self.srv.server_address[1]
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        return self

    def __exit__(self, *a):
        self.srv.shutdown()


class CommonSh(unittest.TestCase):
    def test_syntax(self):
        self.assertEqual(subprocess.run(["/bin/bash", "-n", str(ROOT / "kit/lib/common.sh")]).returncode, 0)

    def test_copies_in_installers_equal_the_source(self):
        r = subprocess.run(["python3", str(ROOT / "tools/build/sync_common_sh.py"), "--check"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_the_laydown_scripts_use_the_shared_block_and_no_local_definitions(self):
        for name in ("lay-down-27.sh", "make-kernel-collections.sh"):
            text = (ROOT / "kit/laydown" / name).read_text()
            self.assertIn("# >>> common.sh progress", text)
            self.assertEqual(len(re.findall(r"^(step|ok|note|system_stop)\(\)", text, re.M)), 4, name)

    def test_setup_and_golden_gate_use_the_shared_block_for_step_ok_note(self):
        """CLL-L2: the one-line copies of step/ok/note in the two app scripts are gone; the block is the only definition.
        Golden Gate keeps its own system_stop below the block (it names the macOS version), which overrides the block's."""
        for name in ("nullmoth-setup.sh", "nullmoth-golden-gate.sh"):
            text = (ROOT / "mac/Resources" / name).read_text()
            self.assertIn("# >>> common.sh progress", text, name)
            self.assertEqual(len(re.findall(r"^(step|ok|note)\(\)", text, re.M)), 3, name)
            self.assertNotIn('step() { echo "STEP $*"; }; ok()', text, name)

    def test_progress_helpers(self):
        r = bash(block("progress") + 'step a b; ok c; note d; system_stop gone')
        self.assertEqual(r.stdout, "STEP a b\nOK   c\nNOTE d\nSYSTEM: gone\nRESULT system\n")
        self.assertEqual(r.returncode, 3)

    def test_fetch_good_file_and_wrong_hash_and_timeout(self):
        good = hashlib.sha256(b"firmware bytes\n").hexdigest()
        with Serve() as s, tempfile.TemporaryDirectory() as d:
            f = block("fetch")
            r = bash(f + f'fetch {s.url}/good {d}/a {good} 10; echo rc=$?; ls {d}')
            self.assertIn("rc=0", r.stdout); self.assertEqual((Path(d) / "a").read_bytes(), b"firmware bytes\n")
            r = bash(f + f'fetch {s.url}/good {d}/b {"0" * 64} 10; echo rc=$?; ls {d}')
            self.assertIn("rc=1", r.stdout)
            self.assertNotIn("b", r.stdout.split("rc=1")[1].split())    # neither b nor b.part is left
            self.assertFalse((Path(d) / "b.part").exists())
            t0 = time.time()
            r = bash(f + f'fetch {s.url}/slow {d}/c "" 1; echo rc=$?', timeout=60)
            self.assertIn("rc=1", r.stdout)
            self.assertLess(time.time() - t0, 25, "the time limit did not cut the download off")

    def test_fetch_any_falls_through_to_the_mirror(self):
        good = hashlib.sha256(b"firmware bytes\n").hexdigest()
        with Serve() as s, tempfile.TemporaryDirectory() as d:
            r = bash(block("fetch") + f'fetch_any {d}/x {good} http://127.0.0.1:1/none {s.url}/good; echo rc=$?')
            self.assertIn("rc=0", r.stdout); self.assertTrue((Path(d) / "x").exists())
            r = bash(block("fetch") + f'fetch_any {d}/y {"1" * 64} http://127.0.0.1:1/none {s.url}/good; echo rc=$?')
            self.assertIn("rc=1", r.stdout); self.assertFalse((Path(d) / "y").exists())

    def test_wait_until_gives_up(self):
        t0 = time.time()
        r = bash(block("deadline") + 'wait_until 2 false; echo rc=$?; wait_until 5 true; echo rc=$?')
        self.assertEqual(r.stdout.split(), ["rc=1", "rc=0"])
        self.assertLess(time.time() - t0, 10)

    def test_mk_work_is_private_and_removed_on_exit_and_on_a_signal(self):
        with tempfile.TemporaryDirectory() as d:
            marker = Path(d) / "path"
            bash(block("work") + f'mk_work || exit 9; echo "$NM_WORK" > {marker}; stat -f %Lp "$NM_WORK" >> {marker}; : > "$NM_WORK/f"')
            path, mode = marker.read_text().split()
            self.assertEqual(mode, "700"); self.assertFalse(Path(path).exists())
            bash(block("work") + f'mk_work; echo "$NM_WORK" > {marker}; kill -TERM $$; sleep 5')
            self.assertFalse(Path(marker.read_text().strip()).exists())

    def test_ryzen_trusted_chain_stops_on_a_path_that_never_reaches_the_root(self):
        text = (ROOT / "mac/Resources/nullmoth-ryzen-power.sh").read_text()
        fn = re.search(r"^trusted_chain\(\) \{.*?^\}\n", text, re.S | re.M).group(0)
        with tempfile.TemporaryDirectory() as d:
            os.chmod(d, 0o700)
            t0 = time.time()
            r = subprocess.run(["/bin/bash", "-c", fn + 'trusted_chain .; echo rc=$?'], cwd=d, capture_output=True, text=True,
                               timeout=15, env={"ROOT_UID": str(os.getuid()), "PATH": "/usr/bin:/bin", "ROOT": "/nowhere"})
            self.assertIn("rc=1", r.stdout)
            self.assertLess(time.time() - t0, 10)

    def test_golden_gate_chain_walk_is_bounded(self):
        text = (ROOT / "mac/Resources/nullmoth-golden-gate.sh").read_text()
        fn = re.search(r"^chain_trusted\(\) \{.*?^\}\n", text, re.S | re.M).group(0)
        self.assertIn('[ "$depth" -le 64 ] || return 1', fn)

    def test_install_system_keeps_every_temporary_file_in_the_private_work_folder(self):
        text = (ROOT / "kit/system/install-system.sh").read_text()
        self.assertIn("# >>> common.sh work", text)
        self.assertIn("mk_work ||", text)
        lines = [l for l in text.splitlines() if "mktemp" in l and not l.lstrip().startswith("#") and "NM_WORK=$(mktemp" not in l]
        self.assertTrue(lines)
        for l in lines:
            self.assertIn('"$NM_WORK/', l, l)

    def test_setup_sh_removes_its_folders_on_every_exit(self):
        text = (ROOT / "mac/Resources/nullmoth-setup.sh").read_text()
        fn = re.search(r"^cleanup\(\) \{.*?\n", text, re.M).group(0)
        trap = re.search(r"^trap cleanup EXIT HUP INT TERM\n", text, re.M)
        self.assertIsNotNone(trap, "no EXIT trap on the main path")
        with tempfile.TemporaryDirectory() as d:
            names = ["T", "KT", "PKGDIR", "ER"]
            for n in names:
                (Path(d) / n).mkdir()
            setup = "".join(f'{n}={d}/{n}; ' for n in names) + 'MOUNTED=""; ' + fn + trap.group(0) + "exit 3\n"
            r = bash(setup)
            self.assertEqual(r.returncode, 3)
            self.assertEqual([n for n in names if (Path(d) / n).exists()], [])


if __name__ == "__main__":
    unittest.main()
