"""B7B-10: which kit parts stay on each graphics path, and that the hybrid-laptop path is opt-in only.

Runs the real not_for_this / in_kit_list / stage_path out of mac/Resources/nullmoth-golden-gate.sh in bash with a fake
manifest reader. Parts: NVRM.kext (only.nvidia), nmxintel=3 (only.test, the take-the-screen argument), IGPU.kext
(only.igpu, the built-in graphics driver), plain.kext (no marker).
"""
import os
import pathlib
import subprocess
import unittest

SCRIPT = pathlib.Path(os.environ.get("GG_SCRIPT", pathlib.Path(__file__).resolve().parents[1] / "mac/Resources/nullmoth-golden-gate.sh"))
TEXT = SCRIPT.read_text()


def cut(name):
    a = TEXT.index(f"\n{name}() ") + 1
    first = TEXT[a:].split("\n", 1)[0]
    end = TEXT.index("\n", a) + 1 if "; }" in first else TEXT.index("\n}\n", a) + 3
    return TEXT[a:end]


FAKE_KV = r'''kv() { case "$1" in
  only.nvidia) echo 1;; only.nvidia.0) echo NVRM.kext;;
  only.test) echo 1;; only.test.0) echo nmxintel=3;;
  only.igpu) echo 1;; only.igpu.0) echo IGPU.kext;;
  *) echo "";; esac; }
'''
HEAD = FAKE_KV + cut("in_kit_list") + cut("not_for_this") + 'EFIKIND=pc; is_macpro6() { return 1; }\n'
PARTS = ["NVRM.kext", "nmxintel=3", "IGPU.kext", "plain.kext"]


def kept(gfx, hybrid):
    prog = HEAD + f'GFX={gfx}; HYBRID={hybrid}\nfor p in {" ".join(PARTS)}; do not_for_this "$p" || echo "$p"; done\n'
    return subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, timeout=30).stdout.split()


class Parts(unittest.TestCase):
    def test_nvidia_keeps_the_nvidia_driver_and_plain_parts_only(self):
        self.assertEqual(kept("nvidia", 0), ["NVRM.kext", "plain.kext"])

    def test_test_path_keeps_the_screen_args_and_the_igpu_driver_not_the_nvidia_driver(self):
        self.assertEqual(kept("test", 0), ["nmxintel=3", "IGPU.kext", "plain.kext"])

    def test_both_keeps_nvidia_and_the_igpu_driver_but_not_the_take_the_screen_args(self):
        self.assertEqual(kept("nvidia", 1), ["NVRM.kext", "IGPU.kext", "plain.kext"])

    def test_a_kit_with_no_igpu_list_behaves_as_before_even_when_opted_in(self):
        prog = HEAD.replace("only.igpu) echo 1;; only.igpu.0) echo IGPU.kext;;", "") + 'GFX=nvidia; HYBRID=1\nfor p in NVRM.kext plain.kext; do not_for_this "$p" || echo "$p"; done\n'
        out = subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, timeout=30).stdout.split()
        self.assertEqual(out, ["NVRM.kext", "plain.kext"])


class OptIn(unittest.TestCase):
    def test_NEG_detection_never_picks_both(self):
        # stage_path run for a PC with a supported NVIDIA card and an Intel display, nothing given on the command line
        prog = ('GPUS_GIVEN=0; DISPLAYS_GIVEN=0; APPLEIDS_GIVEN=0; HYBRID=0\n'
                'nvidia_ids() { echo 10DE:2504; }; card_supported() { return 0; }; upper() { echo "$1" | tr a-z A-Z; }\n'
                'display_ids() { echo 8086:3E92; }; apple_graphics_ids() { echo 8086:3E92; }; accelerated_ids() { :; }\n'
                + cut("stage_path") + 'rdna4_here() { return 1; }\nstage_path; echo "$GFX $HYBRID"\n')
        out = subprocess.run(["/bin/bash", "-c", prog], capture_output=True, text=True, timeout=30).stdout.split()
        self.assertEqual(out, ["nvidia", "0"])

    def test_NEG_only_the_command_line_option_sets_it(self):
        sets = [l.strip() for l in TEXT.splitlines() if "HYBRID=1" in l and not l.strip().startswith("#")]
        self.assertEqual(len(sets), 1, sets)
        self.assertIn("--hybrid-igpu)", sets[0])
        self.assertNotIn("HYBRID", cut("stage_path"))

    def test_the_option_parses(self):
        r = subprocess.run(["/bin/bash", str(SCRIPT), "--hybrid-igpu", "--bogus"], capture_output=True, text=True, timeout=30)
        self.assertIn("unknown option --bogus", r.stdout)   # parsed past --hybrid-igpu, stopped on the next


if __name__ == "__main__":
    unittest.main()
