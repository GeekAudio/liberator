"""The long shell scripts keep their top-level work in main(), called as the last line with the script's own arguments.

Why: straight-line code after the function block cannot be cut out by a test or read as one unit, and a stray top-level
`return` or `local` only fails when that path runs. Each script is added to WRAPPED in the commit that wraps it."""
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WRAPPED = [
    "mac/Resources/nullmoth-setup.sh",
    "mac/Resources/nullmoth-golden-gate.sh",
    "kit/driver_test/install-igpu.sh",
    "kit/driver_apple/install-apple.sh",
    "kit/laydown/lay-down-27.sh",
    "kit/laydown/make-kernel-collections.sh",
]


class MainWrap(unittest.TestCase):
    def test_each_wrapped_script_ends_in_main_and_parses(self):
        for rel in WRAPPED:
            text = (ROOT / rel).read_text()
            lines = [l for l in text.split("\n") if l.strip()]
            self.assertEqual(lines[-1], 'main "$@"', rel)
            self.assertEqual(sum(1 for l in lines if l == "main() {"), 1, rel)
            self.assertEqual(subprocess.run(["/bin/bash", "-n", str(ROOT / rel)], capture_output=True).returncode, 0, rel)

    def test_nothing_runs_at_top_level_after_main_is_defined(self):
        for rel in WRAPPED:
            text = (ROOT / rel).read_text()
            after = text.split("\nmain() {\n", 1)[1]
            body, _, tail = after.rpartition('\n}\nmain "$@"')
            self.assertEqual(tail.strip(), "", rel)
            self.assertIn("\n", body, rel)


if __name__ == "__main__":
    unittest.main()
