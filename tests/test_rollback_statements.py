"""make-kernel-collections.sh and nullmoth-v3-kit.sh state what they write, and the code matches the statement."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MKC = (ROOT / "kit/laydown/make-kernel-collections.sh").read_text()
V3 = (ROOT / "mac/Resources/nullmoth-v3-kit.sh").read_text()
CODE = lambda t: "\n".join(l for l in t.splitlines() if not l.lstrip().startswith("#"))


class Rollback(unittest.TestCase):
    def test_make_kernel_collections_header_says_it_writes_only_work_and_out(self):
        self.assertIn("only under --work", MKC)

    def test_make_kernel_collections_changes_no_system_state(self):
        code = CODE(MKC)
        for forbidden in (r"\bnvram\b", r"\bbless\b", r"\bcsrutil\b", r"\blaunchctl\b", r"\bdiskutil\s+(erase|apfs|mount|unmount)",
                          r"kmutil\s+(load|install|create\s+-n\s+aux)", r">\s*/(Library|System|etc|private)/", r"\b(cp|mv|rm|mkdir)\b[^|;\n]*\s/(Library|System|etc)/"):
            self.assertIsNone(re.search(forbidden, code), forbidden)

    def test_make_kernel_collections_places_each_file_atomically(self):
        self.assertIn('mv -f "$OUT/$name.new" "$OUT/$name"', MKC)

    def test_v3_kit_sets_the_old_kit_aside_and_puts_it_back_on_failure(self):
        self.assertIn("Rollback:", V3)
        self.assertIn('mv "$DEST" "$WORK/old"', V3)
        self.assertRegex(V3, r'if ! mv "\$K" "\$DEST"; then\n\s*\[ -e "\$WORK/old" \] && mv "\$WORK/old" "\$DEST"')

    def test_the_forbidden_pattern_can_match(self):
        self.assertTrue(re.search(r"\bnvram\b", "nvram boot-args=x"))


if __name__ == "__main__":
    unittest.main()
