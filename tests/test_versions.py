"""tools/build/versions.env and tools/build/print_versions.sh: the pin file exists, the printer warns on a mismatch and never fails."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PRINT = ROOT / "tools/build/print_versions.sh"


def run(env_text):
    with tempfile.TemporaryDirectory() as d:
        f = Path(d) / "v.env"; f.write_text(env_text)
        r = subprocess.run(["bash", str(PRINT)], capture_output=True, text=True, env={**os.environ, "NM_VERSIONS_ENV": str(f)}, timeout=60)
    return r.returncode, r.stdout


class Versions(unittest.TestCase):
    def test_pin_file_lists_every_tool(self):
        text = (ROOT / "tools/build/versions.env").read_text()
        for k in ("PYTHON=", "SWIFT=", "RUST=", "DOTNET=", "SHELLCHECK=", "RUFF=", "LLVM="):
            self.assertIn(k, text)

    def test_a_wrong_pin_warns_and_still_exits_zero(self):
        rc, out = run("PYTHON=2.7\n")
        self.assertEqual(rc, 0)
        self.assertIn("WARNING python", out)

    def test_a_matching_pin_does_not_warn(self):
        import sys
        rc, out = run("PYTHON=%d.%d\n" % sys.version_info[:2])
        self.assertEqual(rc, 0)
        self.assertNotIn("WARNING python", out)

    def test_a_missing_file_is_not_fatal(self):
        r = subprocess.run(["bash", str(PRINT)], capture_output=True, text=True, env={**os.environ, "NM_VERSIONS_ENV": "/nonexistent/x.env"})
        self.assertEqual(r.returncode, 0)

    def test_the_mac_build_prints_them(self):
        self.assertIn("print_versions.sh", (ROOT / "mac/build.sh").read_text())

    def test_the_windows_release_prints_them(self):
        self.assertIn("print_versions.sh", (ROOT / "tools/build/windows_release.py").read_text())

    def test_ruff_config_exists(self):
        self.assertIn('select = ["E", "F", "W", "B", "UP"]', (ROOT / "ruff.toml").read_text())


if __name__ == "__main__":
    unittest.main()
