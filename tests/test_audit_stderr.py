"""tools/check/audit_stderr.py sorts every `2>/dev/null` in the big installers; the redirects that hid a write failure now say so."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[0:0] = [str(ROOT / "tools" / g) for g in ("build", "check", "corpus")]
import audit_stderr  # noqa: E402


class AuditStderr(unittest.TestCase):
    def test_classifier_both_directions(self):
        self.assertEqual(audit_stderr.classify('x=$(defaults read com.x key 2>/dev/null)'), "probe")
        self.assertEqual(audit_stderr.classify('command -v curl >/dev/null 2>&1'), "probe")
        self.assertEqual(audit_stderr.classify('cp "$a" "$b" 2>/dev/null'), "ACTION")
        self.assertEqual(audit_stderr.classify('diskutil unmount force "$m" 2>/dev/null'), "ACTION")
        self.assertEqual(audit_stderr.classify('diskutil info "$m" 2>/dev/null'), "probe")
        self.assertEqual(audit_stderr.classify('nvram boot-args=x 2>/dev/null'), "ACTION")
        self.assertEqual(audit_stderr.classify('nvram boot-args 2>/dev/null'), "probe")

    def test_every_script_is_counted_and_actions_are_a_minority(self):
        res = audit_stderr.audit()
        self.assertEqual(sorted(res), sorted(audit_stderr.SCRIPTS))
        total = sum(len(v) for v in res.values())
        self.assertGreater(total, 200)
        self.assertLess(sum(1 for v in res.values() for r in v if r["kind"] == "ACTION"), total // 3)

    def test_copies_that_failed_silently_now_leave_a_note(self):
        setup = (ROOT / "mac/Resources/nullmoth-setup.sh").read_text()
        self.assertIn('note "could not keep a copy of the uninstaller', setup)
        self.assertIn('note "could not keep a copy of this script', setup)
        self.assertIn('note "could not hand the cryptex content to root', (ROOT / "kit/laydown/lay-down-27.sh").read_text())


if __name__ == "__main__":
    unittest.main()
