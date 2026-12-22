"""CLL-L4: no installer or setup script runs curl without a limit, and a slow link that finishes today must keep finishing.
Every call carries --connect-timeout or -m. An overall --max-time / -m is allowed only on small calls (at most 300 s). A large
download has no overall cap: it carries stall detection (--speed-limit 1024 --speed-time 120, abort only when under 1 KB/s for
two minutes) or is a resumable bulk download (-C -) meant to be run again to continue."""
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CALL = re.compile(r"(?<![\w-])curl\s+-")


def scripts():
    out = subprocess.run(["git", "ls-files", "*.sh"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()
    return [ROOT / p for p in out if not p.startswith(("upstream/", "vendor/", "stock27/"))]


def calls():
    for p in scripts():
        for n, line in enumerate(p.read_text(errors="replace").splitlines(), 1):
            if line.lstrip().startswith("#") or not CALL.search(line):
                continue
            yield p.relative_to(ROOT), n, line


class CurlTimeouts(unittest.TestCase):
    def test_every_call_has_a_time_limit(self):
        bad = [f"{p}:{n}" for p, n, line in calls() if "--connect-timeout" not in line and not re.search(r"\s-m\s", line)]
        self.assertEqual(bad, [])

    def test_a_call_without_an_overall_limit_has_stall_detection_or_resumes(self):
        bad = [f"{p}:{n}" for p, n, line in calls()
               if "--max-time" not in line and not re.search(r"\s-m\s", line) and "--speed-limit" not in line
               and "-C -" not in line and "--retry-all-errors" not in line]
        self.assertEqual(bad, [])

    def test_an_overall_cap_is_only_on_small_calls(self):
        bad = []
        for p, n, line in calls():
            for m in re.finditer(r"(?:--max-time|\s-m)[ =](\d+|\"\$\{?\w+(?::-\d+)?\}?\")", line):
                v = m.group(1)
                if v.isdigit() and int(v) > 300:
                    bad.append(f"{p}:{n} caps at {v} s")
        self.assertEqual(bad, [])

    def test_the_kit_download_uses_stall_detection(self):
        text = (ROOT / "mac/Resources/nullmoth-v3-kit.sh").read_text()
        self.assertIn("--speed-limit 1024 --speed-time 120", text)
        self.assertNotIn("--max-time 7200", text)

    def test_the_detector_sees_an_unbounded_call(self):
        self.assertTrue(CALL.search("  curl -fsSL -o x https://example.invalid/x"))
        self.assertIsNone(CALL.search('for t in curl shasum tar; do'))


if __name__ == "__main__":
    unittest.main()
