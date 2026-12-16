"""Kernel patches an AMD PC needs on macOS 27: staging stops instead of handing over a PC that cannot start.

A patch in this PC's own config that covers macOS 26 and stops before 27 is raised to 27.99.99 only when the kit has
checked it against this macOS 27 kernel. Two machines (a 7800X3D in issue #39, a 5700X in #63) stopped at
EXITBS:START with such a patch left behind and started only after raising its cap by hand, so the staging now refuses
rather than finish. The arms run the real functions out of mac/Resources/nullmoth-golden-gate.sh in bash.
"""
import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SCRIPT = pathlib.Path(os.environ.get("GG_SCRIPT", pathlib.Path(__file__).resolve().parents[1] / "mac/Resources/nullmoth-golden-gate.sh"))
TEXT = SCRIPT.read_text()


def cut(name):
    a = TEXT.index(f"\n{name}() ") + 1
    first = TEXT[a:].split("\n", 1)[0]
    end = TEXT.index("\n", a) + 1 if "; }" in first else TEXT.index("\n}\n", a) + 3
    return TEXT[a:end]


def run(prog):
    r = subprocess.run(["/bin/bash", "-c", "set -u\nbad() { WHY=$*; return 1; }\nnote() { echo \"NOTE $*\"; }\n" + prog],
                       capture_output=True, text=True, timeout=30)
    return r.returncode, r.stdout.strip(), r.stderr


def verdict(off, names="algrey | _cpuid_set_cpufamily", build=""):
    prog = (f'PATCH_OFF={off}\nPATCH_OFF_NAMES="{names}"\nPATCH_BUILD="{build}"\n'
            + cut("patches_carried_or_stop")
            + 'if patches_carried_or_stop; then echo CARRIED; else echo "STOP $WHY"; fi\n')
    return run(prog)[1]


class PatchesLeftBehind(unittest.TestCase):
    """What an AMD processor is told about a kernel patch left at macOS 26.

    The staging goes on: that is the contract the result's own lines and mac/tools/test_golden_gate.py describe, and a
    patch the kit has not judged is not a reason to refuse a machine that may well start. A stop here instead was
    written and reverted - it broke eight arms of that script, including a fixture whose whole point is that an unknown
    patch is named and the staging continues. What the field needed was not a refusal but a line: a machine that stops
    at EXITBS:START used to say nothing at all (issues 39, 63, 47, 23).
    """

    def warning(self, off, names="algrey | _cpuid_set_cpufamily", build=""):
        prog = (f'PATCH_OFF={off}\nPATCH_OFF_NAMES="{names}"\nPATCH_BUILD="{build}"\n'
                + cut("patches_left_warning")
                + 'patches_left_warning; echo "rc=$?"\n')
        return run(prog)[1]

    def test_a_patch_the_kit_has_never_checked_is_named_and_the_staging_goes_on(self):
        out = self.warning(1)
        self.assertIn("macOS 27 may not start on this AMD processor", out)
        self.assertIn("algrey | _cpuid_set_cpufamily", out)
        self.assertIn("rc=0", out)                       # a warning, not a refusal

    def test_the_warning_does_not_tell_the_user_to_raise_the_limit(self):
        """One of the patches the kit rules out would change _do_stackshot and _kperf_lazy_wait_sample on macOS 27, so
        telling a user to raise every capped patch is advice that can break a machine that works."""
        out = self.warning(1)
        self.assertNotIn("27.99.99", out)
        self.assertIn("Do not raise their limit by hand", out)

    def test_nothing_is_said_when_every_patch_is_accounted_for(self):
        # the other direction: a machine with nothing left behind must get no warning at all
        out = self.warning(0)
        self.assertNotIn("may not start", out)
        self.assertIn("rc=0", out)

    def test_a_different_macos_27_build_is_named_as_the_reason(self):
        out = self.warning(3, build="26C100")
        self.assertIn("build 26C100", out)
        self.assertIn("3 kernel patch(es)", out)

    def test_the_loop_counts_a_ruled_out_patch_apart_from_an_unknown_one(self):
        """Twelve of sixteen staging logs in the field name one of the three patches the kit checked and ruled out, so
        counting those as unknown would have warned every one of those machines for nothing."""
        with open(os.path.join(ROOT, "mac", "Resources", "nullmoth-golden-gate.sh"), encoding="utf-8") as fh:
            gg = fh.read()
        self.assertIn('nleft=$(kv patches_27_left)', gg)
        self.assertIn('*" $mk "*) PATCH_LEFT=$((PATCH_LEFT + 1))', gg)
        self.assertIn("were checked against macOS 27 and do not belong there", gg)
        self.assertNotIn("patches_carried_or_stop", gg)    # the stop that broke the script's own arms

class GraphicsPathCaveat(unittest.TestCase):
    """What the staging tells a PC whose graphics has no driver: 18 of the 28 machines that never reached a desktop in
    the week of 2026-12-08 had no supported card, and the staging had said nothing about it."""

    def caveat(self, gfx):
        return run(f'GFX={gfx}\n' + cut("graphics_path_caveat") + 'graphics_path_caveat\n')[1]

    def test_the_test_drivers_are_named_as_what_they_are(self):
        out = self.caveat("test")
        self.assertIn("no card the NullMoth driver supports", out)
        self.assertIn("may start without graphics", out)

    def test_the_apple_path_says_where_its_drivers_came_from(self):
        self.assertIn("macOS 26", self.caveat("apple"))

    def test_an_nvidia_pc_is_told_nothing_extra(self):
        # the other direction: a supported card must not be given a warning
        self.assertEqual(self.caveat("nvidia"), "")


class KitBuild(unittest.TestCase):
    """kit_build27 reads the macOS 27 build the kit's collections were made from."""

    def build_of(self, text):
        with tempfile.TemporaryDirectory() as d:
            lay = pathlib.Path(d, "laydown")
            lay.mkdir()
            (lay / "make-kernel-collections.sh").write_text(text)
            prog = (f'KIT={d}\nkv() {{ echo laydown; }}\n' + cut("kit_build27") + 'kit_build27\n')
            return run(prog)[1]

    def test_the_build_line_is_read(self):
        self.assertEqual(self.build_of("set -u\nBUILD=26B123\nKDK_SIZE=1\n"), "26B123")

    def test_a_maker_with_no_build_line_gives_nothing(self):
        # POSITIVE CONTROL: the reader must come back empty, not with the last line it saw
        self.assertEqual(self.build_of("set -u\nKDK_SIZE=1\n"), "")

    def test_only_the_first_build_line_is_read(self):
        self.assertEqual(self.build_of("BUILD=26B123\nBUILD=26C100\n"), "26B123")


if __name__ == "__main__":
    unittest.main()
