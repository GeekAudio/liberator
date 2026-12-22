"""CLL-L7: every `try?` in mac/Sources is listed in docs/cll-l7-tryq.tsv with a class and a reason, and a failed
write, remove, move or create is never dropped silently: those go through SoftFail, which leaves a log line.
Classes: keep = a read or parse whose nil the caller treats as 'not available'; checked = the result is tested on the
spot and the failure branch handles it; surface = the choice-saving writers that report a failed write to the page."""
import collections
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "mac/Sources"
LEDGER = ROOT / "docs/cll-l7-tryq.tsv"
DROPPING = re.compile(r"(^\s*|[;{]\s*|_ = )try\? (FileManager\.default\.|fm\.)(removeItem|moveItem|createDirectory|copyItem|setAttributes)"
                      r"|(^\s*|[;{]\s*|_ = )try\? SavedReports\.(create|append)")


def listed():
    out = collections.Counter()
    classes = {}
    for line in LEDGER.read_text().split("\n")[1:]:
        if not line.strip():
            continue
        f, c, t, r = line.split("\t")
        out[(f, t)] += 1
        classes[(f, t)] = (c, r)
    return out, classes


def actual():
    out = collections.Counter()
    for p in sorted(SRC.glob("*.swift")):
        for line in p.read_text().split("\n"):
            if "try?" in line:
                out[(p.name, line.strip())] += 1
    return out


class TryAudit(unittest.TestCase):
    def test_the_dropping_pattern_can_fail(self):
        self.assertTrue(DROPPING.search("    try? FileManager.default.removeItem(at: dir)"))
        self.assertTrue(DROPPING.search("_ = try? SavedReports.create(Data(), in: d, name: n)"))
        self.assertFalse(DROPPING.search('SoftFail.value("x") { try FileManager.default.removeItem(at: dir) }'))
        self.assertFalse(DROPPING.search("let a = try? String(contentsOfFile: p)"))

    def test_no_failed_write_remove_move_or_create_is_dropped_silently(self):
        bad = [f"{p.name}: {l.strip()[:90]}" for p in sorted(SRC.glob("*.swift")) for l in p.read_text().split("\n")
               if DROPPING.search(l) and not l.lstrip().startswith("defer {")]
        self.assertEqual(bad, [])

    def test_every_try_question_is_listed_and_nothing_stale(self):
        have, want = actual(), listed()[0]
        self.assertEqual(sorted((have - want).elements()), [], "a try? with no ledger row")
        self.assertEqual(sorted((want - have).elements()), [], "a ledger row with no try?")

    def test_every_row_has_a_known_class_and_a_reason(self):
        for key, (c, r) in listed()[1].items():
            self.assertIn(c, ("keep", "checked", "surface"), key)
            self.assertTrue(r.strip(), key)

    def test_soft_fail_is_part_of_the_app_build(self):
        self.assertIn("Sources/SoftFail.swift", (ROOT / "mac/build.sh").read_text())


if __name__ == "__main__":
    unittest.main()
