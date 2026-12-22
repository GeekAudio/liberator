"""Every installer and helper script under kit, mac/Resources and p1401 starts strict about unset variables (`set -u`).
The documented exceptions below are the only place a script may skip the rule, so a new script cannot skip it
unnoticed. Each reason is a risk that needs hardware to clear, not a judgement that the rule is wrong."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXCEPTIONS = {
    "mac/Resources/nullmoth-setup.sh": "3,100 lines of straight-line code with 230 optional probes; needs the phase split and a full Mac Pro run first",
    "kit/lib/common.sh": "a sourced library: it must not change the caller's shell options",
    "mac/Resources/nullmoth-probe.sh": "sourced by nullmoth-setup.sh for Send logs: it must not change the caller's shell options",
}
SET_U = re.compile(r"^set (-[a-zA-Z]*u[a-zA-Z]*|-o nounset)\b", re.M)


def scripts():
    for top in ("kit", "mac/Resources", "p1401"):
        for p in sorted((ROOT / top).rglob("*.sh")):
            yield p


class ShellStrict(unittest.TestCase):
    def test_every_script_sets_u(self):
        missing = [str(p.relative_to(ROOT)) for p in scripts()
                   if not SET_U.search(p.read_text(errors="replace")) and str(p.relative_to(ROOT)) not in EXCEPTIONS]
        self.assertEqual(missing, [])

    def test_the_exception_list_has_no_stale_entries(self):
        for e in EXCEPTIONS:
            self.assertFalse(SET_U.search((ROOT / e).read_text()), e + " now sets -u: remove it from EXCEPTIONS")

    def test_the_check_can_fail(self):
        self.assertIsNone(SET_U.search("#!/bin/bash\necho hi\n"))
        self.assertIsNotNone(SET_U.search("#!/bin/bash\nset -u\n"))



class BringupScriptsStayStrict(unittest.TestCase):
    """The five start-up scripts that used to be exceptions: each sets -u before its first command, and every
    positional parameter read outside single quotes carries a default, so a short argument list cannot abort a boot."""
    FILES = ["kit/system/bringup/cryptex-place.sh", "kit/system/bringup/lw-gate.sh", "kit/system/bringup/nvload.sh",
             "kit/system/bringup/ws-gate.sh", "kit/driver_apple/usr/local/libexec/nullmoth/netup.sh"]
    POS = re.compile(r"\$([1-9])(?![0-9])|\$\{[1-9]\}")

    @classmethod
    def bare_positionals(cls, text):
        out = []
        for n, line in enumerate(text.split("\n"), 1):
            if line.lstrip().startswith("#"):
                continue
            for k, seg in enumerate(line.split("'")):
                if k % 2 == 0 and cls.POS.search(seg):
                    out.append(n)
        return out

    def test_the_check_can_fail(self):
        self.assertEqual(self.bare_positionals('f() { echo "$1"; }\n'), [1])
        self.assertEqual(self.bare_positionals("awk '{print $1}'\necho \"${1:-}\"\n"), [])

    def test_each_sets_u_and_has_no_bare_positional(self):
        for rel in self.FILES:
            text = (ROOT / rel).read_text()
            self.assertTrue(SET_U.search(text), rel + " has no set -u")
            self.assertEqual(self.bare_positionals(text), [], rel)

    def test_the_test_hook_files_are_read_with_a_default(self):
        for rel in ("kit/system/bringup/nvload.sh", "kit/system/bringup/ws-gate.sh"):
            text = (ROOT / rel).read_text()
            for name in ("DISPLAY_ELSEWHERE_IOREG", "NO_NVIDIA_IOREG"):
                self.assertNotIn('"$' + name + '"', text, rel)


if __name__ == "__main__":
    unittest.main()
