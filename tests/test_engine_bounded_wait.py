"""windows/App/Engine.cs never waits on the engine process without a limit (source-level; the C# is not compiled here,
so its behaviour is UNVERIFIED until a Windows build runs it)."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class BoundedWait(unittest.TestCase):
    def test_no_parameterless_waitforexit_in_the_app(self):
        for p in (ROOT / "windows/App").glob("*.cs"):
            self.assertIsNone(re.search(r"WaitForExit\(\s*\)", p.read_text()), p.name)

    def test_engine_kills_a_run_that_overstays(self):
        src = (ROOT / "windows/App/Engine.cs").read_text()
        self.assertIn("WaitForExit(MaxRunMilliseconds)", src)
        self.assertIn("p.Kill()", src)
        self.assertRegex(src, r"MaxRunMilliseconds = 60 \* 60 \* 1000")


if __name__ == "__main__":
    unittest.main()
