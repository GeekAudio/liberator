#!/usr/bin/env python3
"""Nothing a root job runs, and no library put into a root process, lives under /usr/local.

Intel Homebrew, and the app's own "Set up Homebrew", give /usr/local/lib (and on many Macs /usr/local itself) to one
user. That user can rename a folder there and put their own script or library at the path, and a root job then runs it.
Arms: every LaunchDaemon and LaunchAgent the kit places names a program outside /usr/local; the start-up script's
library for ospredictiond is not under /usr/local; the installers place no root script there. The negative arm runs the
same check on the plists as they were before the move, so the check can see the problem it guards against."""
import pathlib
import plistlib
import re
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
fails = 0


def arm(name, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail and not ok else ""))
    fails += not ok


def programs(data):
    d = plistlib.loads(data)
    return [a for a in d.get("ProgramArguments", []) + [d.get("Program", "")] if a]


jobs = sorted(list((ROOT / "kit").glob("**/LaunchDaemons/*.plist")) + list((ROOT / "kit").glob("**/LaunchAgents/*.plist"))
              + list((ROOT / "kit/system/daemons").glob("*.plist")) + list((ROOT / "kit/system/agents").glob("*.plist")))
bad = [f"{j.name}: {a}" for j in jobs for a in programs(j.read_bytes()) if a.startswith("/usr/local/")]
arm(f"no job the kit places runs a program from /usr/local ({len(jobs)} plists read)", len(jobs) >= 8 and not bad, "; ".join(bad))
keep = (ROOT / "stock27/kit/a2x-keepalive.sh").read_text()
chg = re.search(r"^CHG=(\S+)", keep, re.M)
arm("the library put into ospredictiond is not under /usr/local", bool(chg) and not chg.group(1).startswith("/usr/local/"),
    chg.group(1) if chg else "no CHG line")
sysinst = (ROOT / "kit/system/install-system.sh").read_text()
arm("install-system places no root script or daemon library under /usr/local",
    "place 755 \"$HERE/libexec/a2x-keepalive.sh\" \"$(r /usr/local" not in sysinst
    and "add 755 \"$CHG\" /usr/local" not in sysinst)
# negative: the plists before the move named /usr/local, and this check finds them
old = subprocess.run(["git", "-C", str(ROOT), "show", "88f908e:kit/system/daemons/com.nullmoth.a2xarm.plist"], capture_output=True)
if old.returncode == 0:
    arm("negative: the a2xarm job before the move ran from /usr/local and the check sees it",
        any(a.startswith("/usr/local/") for a in programs(old.stdout)))
# The AMD helpers (amdil_rtfix, amd_onequeue, rbdest) and the interpreter's libc++ load into the window server and every
# Metal or hosted process: they install to and load from root-owned /Library/NullMoth/lib. The one /usr/local mention
# left is OLDLIB, where a kit payload made before the move keeps them (read from, never loaded from) and whose copies
# the installer removes.
LOADERS = {"kit/driver_apple/install-apple.sh": ("HOOK=/Library/NullMoth/lib/", "ONEQ=/Library/NullMoth/lib/", "RBD=/Library/NullMoth/lib/"),
           "realmac27/gpu/amd_onequeue/amd_onequeue.m": ('dlopen("/Library/NullMoth/lib/rbdest.dylib"',),
           "source/interp/vararg.c": ('dlopen("/Library/NullMoth/lib/rbdest.dylib"',),
           "source/interp/host.c": ('"/Library/NullMoth/lib/arm2x86/libc++.1.0.dylib"',),
           "kit/system/install-system.sh": ('"$(r /Library/NullMoth/lib/arm2x86/libc++.1.0.dylib)"',)}
for path, wants in LOADERS.items():
    text = (ROOT / path).read_text()
    arm(f"{path} loads and installs from /Library/NullMoth/lib", all(w in text for w in wants))
    bad = [l for l in text.splitlines() if ("/usr/local/lib/nullmoth/" in l or "/usr/local/lib/arm2x86/" in l)
           and not l.lstrip().startswith(("#", "//", "/*", "*")) and "OLDLIB" not in l and not l.lstrip().startswith(("rm ", "run rm ")) and "rm -f" not in l and "rm -rf" not in l]
    arm(f"{path} names no load path under /usr/local", not bad, bad[:2])
inst = (ROOT / "kit/driver_apple/install-apple.sh").read_text()
arm("the installer removes the old /usr/local copies", 'rm -f "$DATA$OLDLIB/$o"' in inst)
old = subprocess.run(["git", "-C", str(ROOT), "show", "271c488:kit/driver_apple/install-apple.sh"], capture_output=True, text=True)
if old.returncode == 0:
    arm("negative: the installer before the move named /usr/local/lib/nullmoth and the check sees it",
        "HOOK=/usr/local/lib/nullmoth/" in old.stdout)
print(f"{fails} failed")


class Arms(unittest.TestCase):
    """The checks above run as the module loads; this counts them for unittest discover."""
    def test_every_arm_passes(self):
        self.assertEqual(fails, 0)


if __name__ == "__main__":
    sys.exit(1 if fails else 0)
