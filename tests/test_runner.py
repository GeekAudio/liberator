"""tools/test-all.sh is the one test command and it covers mac/tools as well as tests/."""
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNNER = ROOT / "tools/test-all.sh"


class Runner(unittest.TestCase):
    def test_syntax_and_strict_mode(self):
        self.assertEqual(subprocess.run(["bash", "-n", str(RUNNER)]).returncode, 0)
        self.assertIn("set -u -o pipefail", RUNNER.read_text())

    def test_covers_both_test_trees_and_the_swift_check(self):
        text = RUNNER.read_text()
        for needle in ("unittest discover -s tests", "mac/tools/test_*.py", "swiftc -typecheck mac/Sources/*.swift", "bash -n"):
            self.assertIn(needle, text)

    def test_docs_name_only_the_runner(self):
        for name in ("DEVELOPING.md", "CONTRIBUTING.md"):
            text = (ROOT / name).read_text()
            self.assertIn("tools/test-all.sh", text)
            self.assertNotIn("python3 -m unittest discover", text, name)

    def test_the_runner_reports_a_failing_stage(self):
        # a stage list that fails must produce a non-zero status: the exit logic is the last block of the script
        text = RUNNER.read_text()
        self.assertIn('exit 1', text.split('if [ "${#failed[@]}" -gt 0 ]', 1)[1])


if __name__ == "__main__":
    unittest.main()
