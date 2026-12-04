"""Small written rules: the loader's open TODO is a stated limitation, the release-history rule and the tools index exist."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class Docs(unittest.TestCase):
    def test_loader_has_no_open_todo_and_the_limitation_is_documented(self):
        self.assertNotIn("TODO", (ROOT / "loader/src/apfs.rs").read_text())
        self.assertIn("What the loader does not check", (ROOT / "docs/HOW-IT-WORKS.md").read_text())
        self.assertIn("What the loader does not check", (ROOT / "loader/src/apfs.rs").read_text())

    def test_release_history_rule_is_written(self):
        self.assertIn("## Release history", (ROOT / "DEVELOPING.md").read_text())

    def test_tools_index_lists_every_script(self):
        index = (ROOT / "tools/README.md").read_text()
        missing = [p.name for p in (ROOT / "tools").iterdir()
                   if p.is_file() and p.name not in ("README.md",) and not p.name.startswith(("__", ".")) and p.name not in index]
        self.assertEqual(missing, [])


if __name__ == "__main__":
    unittest.main()
