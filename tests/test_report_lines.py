import sys
import unittest
from pathlib import Path

sys.path[0:0] = [str(Path(__file__).resolve().parents[1] / "tools" / g) for g in ("build", "check", "corpus")]
import report_lines  # noqa: E402


class ReportLines(unittest.TestCase):
    def test_selftest(self):
        self.assertTrue(report_lines.selftest())


if __name__ == "__main__":
    unittest.main()
