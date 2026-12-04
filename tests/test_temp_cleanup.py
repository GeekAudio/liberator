"""Every temporary file or folder the shipped installers make is removed again: each `X=$(mktemp ...)` is either under
the run's own $NM_WORK (removed by mk_work's trap) or has an `rm` of that variable in the same script (the script's
cleanup(), its trap, or an inline removal), or is a mount folder taken away with rmdir after the unmount. Only the
apple-hda log is kept on purpose: it is the record the user sends."""
import pathlib
import re
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
KEPT = {("mac/Resources/nullmoth-apple-hda.sh", "LOG")}
MAKE = re.compile(r"\b([A-Za-z_][A-Za-z0-9_]*)=\$\(mktemp\b([^)]*)\)")


def leaks(name, text):
    out = []
    for m in MAKE.finditer(text):
        var, args = m.group(1), m.group(2)
        if "NM_WORK" in args or (name, var) in KEPT:
            continue
        v = re.escape(var)
        removed = re.search(r'rm -(?:rf|fr|f|r)\b[^;|&\n]*"\$\{?' + v + r'[}:"/]', text) \
            or re.search(r"rm -(?:rf|fr|f|r)\b[^;|&\n]*\$" + v + r"\b", text) \
            or re.search(r'rmdir "\$' + v + '"', text) \
            or (re.search(r'\bmounted=\$' + v + r"\b", text) and 'rmdir "$mounted"' in text)
        if not removed:
            out.append(f"{name}:{text[:m.start()].count(chr(10)) + 1} {var}")
    return out


class TempCleanup(unittest.TestCase):
    def test_shipped_scripts_remove_their_temp_paths(self):
        names = subprocess.run(["git", "ls-files", "kit/*.sh", "mac/Resources/*.sh", "p1401/*.sh"], cwd=ROOT,
                               capture_output=True, text=True, check=True).stdout.split()
        found = [x for n in names for x in leaks(n, (ROOT / n).read_text(errors="replace"))]
        self.assertEqual(found, [])

    def test_control_finds_a_planted_leak(self):
        self.assertEqual(leaks("x.sh", 'D=$(mktemp -d /var/tmp/x.XXXX)\necho "$D"\n'), ["x.sh:1 D"])
        self.assertEqual(leaks("x.sh", 'D=$(mktemp -d /var/tmp/x.XXXX)\nrm -rf "$D"\n'), [])
        # the Preboot case before the fix: unmounted, but the empty folder stayed
        old = 'pmp=$(mktemp -d /private/var/tmp/gg-preboot.XXXXXX); mounted=$pmp\n[ -z "$mounted" ] || umount "$mounted"\n'
        self.assertEqual(leaks("gg.sh", old), ["gg.sh:1 pmp"])


if __name__ == "__main__":
    unittest.main()
