"""tools/check/audit_unset.py finds variables a script reads without a default and never assigns (what `set -u` aborts on).
The six scripts still without `set -u` are audited: the only reads left are awk fields, perl locals, values the script
loads from its own sourced record, and one test hook, each guarded on the same line."""
import unittest
from pathlib import Path

from tools.check.audit_unset import audit

ROOT = Path(__file__).resolve().parents[1]
SIX = ["kit/driver_apple/install-apple.sh", "kit/driver_test/install-igpu.sh", "kit/laydown/lay-down-27.sh",
       "kit/laydown/make-kernel-collections.sh", "mac/Resources/nullmoth-golden-gate.sh", "mac/Resources/nullmoth-setup.sh",
       "kit/driver_apple/usr/local/libexec/nullmoth/netup.sh", "kit/system/bringup/cryptex-place.sh", "kit/system/bringup/lw-gate.sh",
       "kit/system/bringup/nvload.sh", "kit/system/bringup/ws-gate.sh"]
ACCEPTED = {"NF", "buf", "CFGPART", "CFGREL", "OLD_SBM", "GG_DSCDIRS", "GG_SAFE_READ_FOR_TESTS"}


class AuditUnset(unittest.TestCase):
    def test_it_finds_a_planted_unset_variable(self):
        self.assertIn("PLANTED", audit('echo "$PLANTED"\nX=1\necho "$X" "${Y:-d}"\n'))
        self.assertNotIn("X", audit('X=1\necho "$X"\n'))
        self.assertNotIn("Y", audit('echo "${Y:-d}"\n'))

    def test_assignments_by_loops_and_read_count(self):
        self.assertEqual(audit('for f in a b; do echo "$f"; done\nread -r line\necho "$line"\n'), {})

    def test_the_six_scripts_have_only_the_accepted_reads(self):
        for rel in SIX:
            found = set(audit((ROOT / rel).read_text(errors="replace")))
            self.assertEqual(found - ACCEPTED, set(), rel)


if __name__ == "__main__":
    unittest.main()
