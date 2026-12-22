#!/usr/bin/env python3
"""The kit installers keep Apple's original programs (and the programs each later install replaced) so uninstall can put
them back. Kept with `cp -p`, a set-id program keeps its set-id bit: in a folder anyone can enter, the old copy stays
runnable as root after Apple patches the one in place. A stock Mac has no second set-id copy. Each installer makes its
originals folder (and install-system its backups folder) root-only (700) every time it installs.

The check is on the installers' own lines: the line that creates the folder also makes it 700. A mutant without the
chmod must fail. Run: python3 tests/test_originals_root_only.py
"""
import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CASES = [  # installer, folder variable, the creating command's pattern
    ("kit/system/install-system.sh", "ORIG", r'mkdir -p "\$ORIG"'),
    ("kit/system/install-system.sh", "(dirname \"$RUNBK\")", r'\[ -d "\$\(dirname "\$RUNBK"\)" \]'),
    ("kit/system/install-system.sh", "RUNBK", r'mkdir -p "\$RUNBK\$\(dirname'),
    ("kit/driver/install-driver.sh", "ORIG", r'mkdir -p "\$ORIG"'),
    ("kit/driver_apple/install-apple.sh", "KEPT", r'mkdir -p "\$STATE" "\$KEPT"'),
    ("kit/driver_test/install-igpu.sh", "KEPT", r'mkdir -p "\$STATE" "\$KEPT"'),
]
fails = 0


def arm(name, ok):
    global fails
    print(("ok   " if ok else "FAIL ") + name)
    fails += 0 if ok else 1


def locked(text, var, create):
    """True when every line that creates the folder also chmods it 700 (that line or the one after it)."""
    lines = text.splitlines()
    hits = [i for i, l in enumerate(lines) if re.search(create, l)]
    rx = re.compile(r'chmod 700[^;\n]*' + re.escape('"$' + var))
    return bool(hits) and all(rx.search("\n".join(lines[i:i + 2])) for i in hits)


for path, var, create in CASES:
    text = open(os.path.join(HERE, path)).read()
    arm(f"{path}: the {var} folder is made root-only where it is created", locked(text, var, create))
    mutant = text.replace("chmod 700", "chmod 755")
    arm(f"mutant: {path} without the root-only chmod fails", not locked(mutant, var, create))


class Arms(unittest.TestCase):
    """The checks above run as the module loads; this counts them for unittest discover."""
    def test_every_arm_passes(self):
        self.assertEqual(fails, 0)


if __name__ == "__main__":
    sys.exit(1 if fails else 0)
