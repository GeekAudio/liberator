"""Every empty `catch { }` in windows/App says why it is safe to ignore (a `// best effort:` or other comment on the same line).
Source-level only: the C# is not compiled here."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EMPTY = re.compile(r"catch\s*(\(\s*[\w.]+\s*\w*\s*\))?\s*\{\s*\}")


class EmptyCatch(unittest.TestCase):
    def test_every_empty_catch_is_explained(self):
        bad = []
        for p in sorted((ROOT / "windows/App").glob("*.cs")):
            for n, line in enumerate(p.read_text().splitlines(), 1):
                if EMPTY.search(line) and "//" not in line and "/*" not in line:
                    bad.append(f"{p.name}:{n}")
        self.assertEqual(bad, [])

    def test_the_pattern_catches_an_unexplained_one(self):
        self.assertTrue(EMPTY.search("try { x(); } catch (Exception) { }"))
        self.assertTrue(EMPTY.search("catch { }"))
        self.assertFalse(EMPTY.search("catch (Exception e) { Log(e); }"))


if __name__ == "__main__":
    unittest.main()
